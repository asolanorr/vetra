#include "backend.h"

#include <QDir>
#include <QProcess>
#include <QVideoFrame>
#include <QVideoFrameFormat>

#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <cstring>
#include <memory>
#include <utility>

namespace {
void stopPipeline(GstElement *&pipeline) {
    if (!pipeline)
        return;
    auto *bus = gst_element_get_bus(pipeline);
    gst_bus_set_sync_handler(bus, nullptr, nullptr, nullptr);
    gst_object_unref(bus);
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(std::exchange(pipeline, nullptr));
}

GstElement *makePipeline(const char *description, QString &error) {
    GError *failure = nullptr;
    auto *pipeline = gst_parse_launch(description, &failure);
    if (failure) {
        error = QString::fromUtf8(failure->message);
        g_error_free(failure);
        if (pipeline)
            gst_object_unref(pipeline);
        return nullptr;
    }
    return pipeline;
}
}

Backend::Backend(bool demo, QObject *parent) : QObject(parent), m_demo(demo) {
    gst_init(nullptr, nullptr);
}

Backend::~Backend() {
    m_sink.clear();
    stop();
}

QString Backend::status() const {
    if (!m_error.isEmpty())
        return tr("Capture unavailable · %1").arg(m_error);
    if (live())
        return m_demo ? tr("Test signal") : tr("Live · 1080p60");
    return active() ? tr("Waiting for video…") : tr("Capture stopped");
}

QString Backend::audioStatus() const {
    return m_audioError.isEmpty() ? QString() : tr("Audio unavailable · %1").arg(m_audioError);
}

void Backend::setVideoSink(QVideoSink *sink) {
    m_sink = sink;
}

void Backend::start() {
    if (active())
        return;
    m_error.clear();
    m_audioError.clear();

    const QDir devices("/dev/v4l/by-id");
    const auto candidates = devices.entryList({"usb-*Game_Capture_Neo*-video-index0"}, QDir::Files | QDir::System);
    if (!m_demo && candidates.isEmpty()) {
        m_error = tr("Connect the Elgato Game Capture Neo and try again.");
        emit changed();
        return;
    }

    const QByteArray description = QByteArray(m_demo ? "videotestsrc is-live=true pattern=smpte"
                                                     : "v4l2src name=capture io-mode=mmap")
        + " ! video/x-raw,format=NV12,width=1920,height=1080,framerate=60/1"
          " ! appsink name=frames sync=false max-buffers=1 leaky-type=downstream"
          " enable-last-sample=false wait-on-eos=false";
    m_video = makePipeline(description.constData(), m_error);
    if (!m_video) {
        emit changed();
        return;
    }

    QString deviceId;
    if (!m_demo) {
        const QString entry = candidates.first();
        auto *source = gst_bin_get_by_name(GST_BIN(m_video), "capture");
        g_object_set(source, "device", qPrintable(devices.absoluteFilePath(entry)), nullptr);
        gst_object_unref(source);
        deviceId = entry.first(entry.size() - QStringLiteral("-video-index0").size());
    }

    auto *sink = GST_APP_SINK(gst_bin_get_by_name(GST_BIN(m_video), "frames"));
    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = [](GstAppSink *input, gpointer data) {
        auto *sample = gst_app_sink_pull_sample(input);
        if (!sample)
            return GST_FLOW_EOS;
        static_cast<Backend *>(data)->acceptFrame(sample);
        return GST_FLOW_OK;
    };
    gst_app_sink_set_callbacks(sink, &callbacks, this, nullptr);
    gst_object_unref(sink);

    if (!watch(m_video, false)) {
        m_error = tr("Could not start the Neo. Close other capture apps and try again.");
        stop();
        return;
    }
    if (!m_demo)
        findAudio(deviceId);
    emit changed();
}

void Backend::stop() {
    ++m_generation;
    if (auto *probe = std::exchange(m_probe, nullptr)) {
        probe->disconnect(this);
        probe->kill();
        probe->deleteLater();
    }
    stopPipeline(m_audio);
    stopPipeline(m_video);
    {
        const std::lock_guard lock(m_frameMutex);
        if (auto *sample = std::exchange(m_latest, nullptr))
            gst_sample_unref(sample);
    }
    m_live = false;
    if (m_sink)
        m_sink->setVideoFrame({});
    emit changed();
}

bool Backend::watch(GstElement *pipeline, bool audio) {
    struct Watch {
        Backend *backend;
        unsigned generation;
        bool audio;
    };
    auto *bus = gst_element_get_bus(pipeline);
    gst_bus_set_sync_handler(bus, [](GstBus *, GstMessage *message, gpointer data) {
        const auto watch = *static_cast<Watch *>(data);
        if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR || GST_MESSAGE_TYPE(message) == GST_MESSAGE_EOS) {
            GError *failure = nullptr;
            if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR)
                gst_message_parse_error(message, &failure, nullptr);
            const QString error = failure ? QString::fromUtf8(failure->message) : tr("The stream ended.");
            g_clear_error(&failure);
            QMetaObject::invokeMethod(watch.backend, [watch, error] {
                auto *backend = watch.backend;
                if (watch.generation != backend->m_generation)
                    return;
                if (watch.audio)
                    backend->failAudio(error);
                else {
                    backend->m_error = error;
                    backend->stop();
                }
            }, Qt::QueuedConnection);
        }
        gst_message_unref(message);
        return GST_BUS_DROP;
    }, new Watch{this, m_generation, audio}, [](gpointer data) { delete static_cast<Watch *>(data); });
    gst_object_unref(bus);
    return gst_element_set_state(pipeline, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE;
}

void Backend::acceptFrame(GstSample *sample) {
    const std::lock_guard lock(m_frameMutex);
    if (auto *previous = std::exchange(m_latest, sample))
        gst_sample_unref(previous);
    // A slow GUI gets the newest frame instead of playing through a backlog.
    if (!std::exchange(m_frameQueued, true))
        QMetaObject::invokeMethod(this, &Backend::presentFrame, Qt::QueuedConnection);
}

void Backend::presentFrame() {
    std::unique_ptr<GstSample, decltype(&gst_sample_unref)> sample(nullptr, gst_sample_unref);
    {
        const std::lock_guard lock(m_frameMutex);
        m_frameQueued = false;
        sample.reset(std::exchange(m_latest, nullptr));
    }
    if (!sample || !m_sink)
        return;

    GstVideoInfo info{};
    GstVideoFrame source{};
    if (!gst_video_info_from_caps(&info, gst_sample_get_caps(sample.get()))
        || !gst_video_frame_map(&source, &info, gst_sample_get_buffer(sample.get()), GST_MAP_READ))
        return;

    const int width = GST_VIDEO_FRAME_WIDTH(&source);
    const int height = GST_VIDEO_FRAME_HEIGHT(&source);
    QVideoFrameFormat format(QSize(width, height), QVideoFrameFormat::Format_NV12);
    format.setColorSpace(info.colorimetry.matrix == GST_VIDEO_COLOR_MATRIX_BT601
                             ? QVideoFrameFormat::ColorSpace_BT601 : QVideoFrameFormat::ColorSpace_BT709);
    format.setColorRange(info.colorimetry.range == GST_VIDEO_COLOR_RANGE_0_255
                             ? QVideoFrameFormat::ColorRange_Full : QVideoFrameFormat::ColorRange_Video);
    QVideoFrame frame(format);
    const bool mapped = frame.map(QVideoFrame::WriteOnly);
    if (mapped) {
        for (int plane = 0; plane < 2; ++plane) {
            const auto *input = static_cast<const uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&source, plane));
            auto *output = frame.bits(plane);
            const int inputStride = GST_VIDEO_FRAME_PLANE_STRIDE(&source, plane);
            const int outputStride = frame.bytesPerLine(plane);
            const int rows = plane == 0 ? height : height / 2;
            if (inputStride == width && outputStride == width) {
                std::memcpy(output, input, static_cast<size_t>(width) * rows);
            } else {
                for (int row = 0; row < rows; ++row)
                    std::memcpy(output + row * outputStride, input + row * inputStride, width);
            }
        }
        frame.unmap();
    }
    gst_video_frame_unmap(&source);

    if (mapped) {
        m_sink->setVideoFrame(frame);
        if (!std::exchange(m_live, true))
            emit changed();
    }
}

void Backend::findAudio(const QString &deviceId) {
    auto *probe = m_probe = new QProcess(this);
    connect(probe, &QProcess::errorOccurred, this, [this, probe](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        m_probe = nullptr;
        failAudio(probe->errorString());
        probe->deleteLater();
    });
    connect(probe, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, probe, deviceId](int code, QProcess::ExitStatus exitStatus) {
        m_probe = nullptr;
        const auto lines = probe->readAllStandardOutput().split('\n');
        probe->deleteLater();
        const auto prefix = QByteArray("alsa_input.") + deviceId.toUtf8() + '-';
        QByteArray name;
        for (const auto &line : lines) {
            const auto fields = line.split('\t');
            if (fields.size() > 1 && fields[1].startsWith(prefix)) {
                name = fields[1];
                break;
            }
        }
        if (exitStatus != QProcess::NormalExit || code != 0 || name.isEmpty()) {
            failAudio(tr("The Neo audio input was not found."));
            return;
        }
        m_audio = makePipeline(
            "pulsesrc name=input buffer-time=30000 latency-time=10000 do-timestamp=true"
            " ! queue max-size-buffers=3 max-size-bytes=0 max-size-time=0 leaky=downstream"
            " ! audioconvert ! audioresample ! volume name=gain"
            " ! pulsesink buffer-time=30000 latency-time=10000 sync=false", m_audioError);
        if (!m_audio) {
            emit changed();
            return;
        }
        auto *input = gst_bin_get_by_name(GST_BIN(m_audio), "input");
        g_object_set(input, "device", name.constData(), nullptr);
        gst_object_unref(input);
        setMuted(m_muted);
        if (!watch(m_audio, true))
            failAudio(tr("Could not start audio playback."));
    });
    probe->start("pactl", {"list", "short", "sources"});
}

void Backend::failAudio(const QString &error) {
    m_audioError = error;
    stopPipeline(m_audio);
    emit changed();
}

void Backend::setMuted(bool muted) {
    m_muted = muted;
    if (m_audio) {
        auto *gain = gst_bin_get_by_name(GST_BIN(m_audio), "gain");
        g_object_set(gain, "mute", static_cast<gboolean>(muted), nullptr);
        gst_object_unref(gain);
    }
    emit changed();
}
