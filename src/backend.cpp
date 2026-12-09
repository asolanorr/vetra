#include "backend.h"
#include "framemotion.h"

#include <QDir>
#include <QProcess>
#include <QStandardPaths>
#include <QVideoFrame>
#include <QVideoFrameFormat>

#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <algorithm>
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

Backend::Backend(bool demo, QObject *parent, QString recordingDirectory)
    : QObject(parent), m_demo(demo), m_recordingDirectory(std::move(recordingDirectory)) {
    gst_init(nullptr, nullptr);
    m_midpointTimer.setSingleShot(true);
    m_midpointTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_midpointTimer, &QTimer::timeout, this, [this] {
        publish(std::exchange(m_midpoint, {}), m_midpointCaptured);
    });
    m_metricsTimer.setInterval(500);
    connect(&m_metricsTimer, &QTimer::timeout, this, &Backend::collectMetrics);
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

void Backend::toggleRecording() {
    if (m_recorder.recording()) {
        m_recorder.stop();
    } else if (live() && !m_recorder.finalizing()) {
        const QString movies = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
        const QString directory = m_recordingDirectory.isEmpty()
            ? QDir(movies.isEmpty() ? QDir::homePath() : movies).filePath("Vetra")
            : m_recordingDirectory;
        m_recorder.start(directory, m_audioDevice, m_demo);
    }
}

void Backend::setVideoSink(QVideoSink *sink) {
    m_sink = sink;
}

void Backend::start() {
    if (active())
        return;
    m_error.clear();
    m_audioError.clear();
    m_audioDevice.clear();

    const QDir devices("/dev/v4l/by-id");
    const auto candidates = devices.entryList({"usb-*Game_Capture_Neo*-video-index0"}, QDir::Files | QDir::System);
    if (!m_demo && candidates.isEmpty()) {
        m_error = tr("Connect the Elgato Game Capture Neo and try again.");
        emit changed();
        return;
    }

    const QByteArray description = QByteArray(m_demo ? "videotestsrc is-live=true pattern=smpte horizontal-speed=4"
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
    resetMetrics();
    emit changed();
}

void Backend::stop() {
    m_recorder.stop();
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
        m_latest = {};
    }
    m_previousFrame = {};
    m_midpointTimer.stop();
    m_midpoint = {};
    m_frameCount = 0;
    m_fpsWindow = {};
    if (std::exchange(m_outputFps, 0))
        emit outputFpsChanged();
    m_live = false;
    resetMetrics();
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

namespace {
QVideoFrame copyFrame(GstSample *sample) {
    GstVideoInfo info{};
    GstVideoFrame source{};
    if (!gst_video_info_from_caps(&info, gst_sample_get_caps(sample))
        || !gst_video_frame_map(&source, &info, gst_sample_get_buffer(sample), GST_MAP_READ))
        return {};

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

    if (!mapped)
        return {};
    const auto timestamp = GST_BUFFER_PTS(gst_sample_get_buffer(sample));
    if (GST_CLOCK_TIME_IS_VALID(timestamp))
        frame.setStartTime(static_cast<qint64>(timestamp / GST_USECOND));
    return frame;
}
}

void Backend::acceptFrame(GstSample *sample) {
    const std::unique_ptr<GstSample, decltype(&gst_sample_unref)> owned(sample, gst_sample_unref);
    Presentation next;
    next.firstCaptured = next.captured = Clock::now();
    m_captureCount.fetch_add(1, std::memory_order_relaxed);
    m_recorder.push(owned.get());
    next.effects = m_effects.load();
    next.first = copyFrame(owned.get());
    if (!next.first.isValid())
        return;

    if ((next.effects & (Enhanced | GpuDetail)) == Enhanced)
        sharpenFrame(next.first, sharpness());

    if (next.effects != m_previousEffects)
        m_previousFrame = {};
    m_previousEffects = next.effects;

    if (next.effects & Smooth) {
        auto earlier = std::exchange(m_previousFrame, next.first);
        const auto earlierCaptured = std::exchange(m_previousCaptured, next.captured);
        const auto gap = next.first.startTime() - earlier.startTime();
        // A dropped source frame should never be stretched over a normal interval.
        if (!earlier.isValid())
            return;
        if (earlier.startTime() >= 0 && gap >= 8000 && gap <= 25000)
            next.midpoint = interpolateFrame(earlier, next.first);
        next.first = std::move(earlier);
        next.firstCaptured = earlierCaptured;
        next.midpointCaptured = earlierCaptured + (next.captured - earlierCaptured) / 2;
    }

    const std::lock_guard lock(m_frameMutex);
    m_latest = std::move(next);
    // A slow GUI gets the newest pair instead of playing through a backlog.
    if (!std::exchange(m_frameQueued, true))
        QMetaObject::invokeMethod(this, &Backend::presentFrame, Qt::QueuedConnection);
}

void Backend::presentFrame() {
    Presentation next;
    {
        const std::lock_guard lock(m_frameMutex);
        m_frameQueued = false;
        next = std::exchange(m_latest, {});
    }
    if (!next.first.isValid() || next.effects != m_effects.load())
        return;
    m_midpointTimer.stop();
    m_midpoint = {};
    publish(std::move(next.first), next.firstCaptured);

    const auto remaining = next.captured + std::chrono::microseconds(8333) - Clock::now();
    if (next.midpoint.isValid() && remaining > Clock::duration::zero()) {
        m_midpoint = std::move(next.midpoint);
        m_midpointCaptured = next.midpointCaptured;
        m_midpointTimer.start(std::chrono::ceil<std::chrono::milliseconds>(remaining));
    }
}

void Backend::publish(QVideoFrame frame, Clock::time_point captured) {
    if (!frame.isValid() || !m_sink)
        return;
    {
        const std::lock_guard lock(m_metricsMutex);
        m_pendingRender = {m_pendingRender.serial + 1, captured};
    }
    m_sink->setVideoFrame(frame);
    if (!std::exchange(m_live, true))
        emit changed();

    const auto now = Clock::now();
    if (m_frameCount == 0)
        m_fpsWindow = now;
    ++m_frameCount;
    const auto elapsed = now - m_fpsWindow;
    if (elapsed >= std::chrono::seconds(1)) {
        const int fps = qRound((m_frameCount - 1) / std::chrono::duration<double>(elapsed).count());
        m_frameCount = 1;
        m_fpsWindow = now;
        if (std::exchange(m_outputFps, fps) != fps)
            emit outputFpsChanged();
    }
}

void Backend::setRenderWindow(QQuickWindow *window) {
    connect(window, &QQuickWindow::beforeSynchronizing, this, [this] {
        const std::lock_guard lock(m_metricsMutex);
        m_syncedRender = m_pendingRender;
    }, Qt::DirectConnection);
    connect(window, &QQuickWindow::frameSwapped, this, [this] {
        const auto now = Clock::now();
        const std::lock_guard lock(m_metricsMutex);
        if (m_syncedRender.serial == m_lastRender)
            return;
        m_lastRender = m_syncedRender.serial;
        if (m_syncedRender.captured == Clock::time_point{})
            return;
        ++m_renderCount;
        m_renderLatency += std::chrono::duration_cast<std::chrono::microseconds>(now - m_syncedRender.captured);
    }, Qt::DirectConnection);
}

void Backend::setShowMetrics(bool enabled) {
    if (m_showMetrics == enabled)
        return;
    m_showMetrics = enabled;
    resetMetrics();
    emit changed();
}

void Backend::resetMetrics() {
    m_captureCount.exchange(0, std::memory_order_relaxed);
    {
        const std::lock_guard lock(m_metricsMutex);
        m_lastRender = m_pendingRender.serial;
        m_pendingRender.captured = {};
        m_syncedRender = m_pendingRender;
        m_renderCount = 0;
        m_renderLatency = {};
    }
    m_metrics.clear();
    m_metricsWindow = Clock::now();
    if (m_showMetrics && active())
        m_metricsTimer.start();
    else
        m_metricsTimer.stop();
    emit metricsChanged();
}

void Backend::collectMetrics() {
    const auto elapsed = std::chrono::duration<double>(Clock::now() - m_metricsWindow).count();
    m_metricsWindow = Clock::now();
    const int captured = m_captureCount.exchange(0, std::memory_order_relaxed);
    int rendered;
    std::chrono::microseconds latency;
    {
        const std::lock_guard lock(m_metricsMutex);
        rendered = std::exchange(m_renderCount, 0);
        latency = std::exchange(m_renderLatency, {});
    }
    m_metrics = {
        {"capture", captured / elapsed},
        {"render", rendered / elapsed},
    };
    if (rendered > 0)
        m_metrics["latency"] = latency.count() / (1000.0 * rendered);
    emit metricsChanged();
}

void Backend::setSharpness(int strength) {
    const int clamped = std::clamp(strength, 10, 100);
    if (m_sharpness.exchange(clamped) != clamped)
        emit changed();
}

void Backend::setSmooth(bool enabled) {
    setEffect(Smooth, enabled);
}

void Backend::setEnhanced(bool enabled) {
    setEffect(Enhanced, enabled);
}

void Backend::setGpuDetailSupported(bool supported) {
    setEffect(GpuDetail, supported);
}

void Backend::setEffect(unsigned effect, bool enabled) {
    const unsigned before = m_effects.load();
    const unsigned after = enabled ? before | effect : before & ~effect;
    if (before == after)
        return;
    // Upper bits identify mode changes, including a quick toggle off and on.
    m_effects.store(after + 8);
    m_midpointTimer.stop();
    m_midpoint = {};
    m_frameCount = 0;
    if (std::exchange(m_outputFps, 0))
        emit outputFpsChanged();
    emit changed();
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
        m_audioDevice = name;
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
