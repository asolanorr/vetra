#include "recorder.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <gst/app/gstappsrc.h>
#include <gst/gst.h>
#include <utility>

Recorder::Recorder(QObject *parent) : QObject(parent) {
    m_finishDeadline.setSingleShot(true);
    m_finishDeadline.setInterval(8000);
    connect(&m_finishDeadline, &QTimer::timeout, this, [this] {
        finish(tr("The recording did not finish in time."));
    });
}

Recorder::~Recorder() {
    release();
}

QString Recorder::status() const {
    if (!m_error.isEmpty())
        return tr("Recording failed · %1").arg(m_error);
    if (finalizing())
        return tr("Saving recording…");
    if (recording())
        return m_hasAudio ? tr("Recording") : tr("Recording · Video only");
    return m_savedPath.isEmpty() ? QString() : tr("Saved to %1").arg(QDir::toNativeSeparators(m_savedPath));
}

void Recorder::start(const QString &directory, const QByteArray &audioDevice, bool demo) {
    if (m_pipeline)
        return;
    m_savedPath.clear();
    m_error.clear();
    if (!QDir().mkpath(directory)) {
        finish(tr("Could not create %1.").arg(directory));
        return;
    }

    // Reserve a unique filename before handing it to the GStreamer sink.
    QDir folder(directory);
    const QString name = QStringLiteral("Vetra-%1").arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz"));
    for (int suffix = 0; ; ++suffix) {
        const QString stem = suffix ? name + QStringLiteral("-%1").arg(suffix) : name;
        const QString candidate = folder.filePath(stem + ".mkv");
        QFile file(candidate);
        if (file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            m_path = candidate;
            break;
        }
        if (!file.exists()) {
            finish(file.errorString());
            return;
        }
    }

    const bool hasNvenc = gst_registry_check_feature_version(gst_registry_get(), "nvh264enc", 1, 0, 0);
    const QByteArray encoder = hasNvenc
        ? "nvh264enc preset=p4 tune=low-latency zerolatency=true bitrate=20000 gop-size=60"
          " ! video/x-h264,stream-format=avc,alignment=au"
        : "jpegenc quality=87";
    m_hasAudio = demo || !audioDevice.isEmpty();
    QByteArray pipeline =
        "appsrc name=video is-live=true format=time do-timestamp=true block=false"
        " max-buffers=6 max-bytes=0 leaky-type=downstream ! " + encoder +
        " ! mux.video_0 matroskamux name=mux ! filesink name=file sync=false";
    if (m_hasAudio) {
        pipeline += demo ? " audiotestsrc name=audio is-live=true wave=silence"
                         : " pulsesrc name=audio do-timestamp=true";
        pipeline += " ! queue ! audioconvert ! audioresample ! flacenc ! mux.audio_0";
    }

    GError *error = nullptr;
    m_pipeline = gst_parse_launch(pipeline.constData(), &error);
    if (error || !m_pipeline) {
        const QString reason = error ? QString::fromUtf8(error->message) : tr("Could not start the encoder.");
        g_clear_error(&error);
        finish(reason);
        return;
    }

    auto *file = gst_bin_get_by_name(GST_BIN(m_pipeline), "file");
    g_object_set(file, "location", QFile::encodeName(m_path).constData(), nullptr);
    gst_object_unref(file);
    if (m_hasAudio && !demo) {
        auto *audio = gst_bin_get_by_name(GST_BIN(m_pipeline), "audio");
        g_object_set(audio, "device", audioDevice.constData(), nullptr);
        gst_object_unref(audio);
    }

    auto *bus = gst_element_get_bus(m_pipeline);
    struct Watch { Recorder *recorder; unsigned generation; };
    gst_bus_set_sync_handler(bus, [](GstBus *, GstMessage *message, gpointer data) {
        const auto watch = *static_cast<Watch *>(data);
        const auto type = GST_MESSAGE_TYPE(message);
        if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) {
            GError *error = nullptr;
            if (type == GST_MESSAGE_ERROR)
                gst_message_parse_error(message, &error, nullptr);
            const QString reason = error ? QString::fromUtf8(error->message) : QString();
            g_clear_error(&error);
            QMetaObject::invokeMethod(watch.recorder, [watch, reason] {
                if (watch.recorder->m_generation == watch.generation)
                    watch.recorder->finish(reason);
            }, Qt::QueuedConnection);
        }
        gst_message_unref(message);
        return GST_BUS_DROP;
    }, new Watch{this, m_generation}, [](gpointer data) { delete static_cast<Watch *>(data); });
    gst_object_unref(bus);

    if (gst_element_set_state(m_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        finish(tr("Could not start the encoder."));
        return;
    }
    {
        const std::lock_guard lock(m_sourceMutex);
        m_source = gst_bin_get_by_name(GST_BIN(m_pipeline), "video");
        m_configured = false;
    }
    emit changed();
}

void Recorder::push(GstSample *sample) {
    const std::lock_guard lock(m_sourceMutex);
    if (!m_source)
        return;
    auto *source = GST_APP_SRC(m_source);
    if (!m_configured) {
        gst_app_src_set_caps(source, gst_sample_get_caps(sample));
        m_configured = true;
    }
    if (gst_app_src_get_current_level_buffers(source) >= 6)
        return;

    // A private buffer lets the capture driver recycle its own memory immediately.
    auto *buffer = gst_buffer_copy_deep(gst_sample_get_buffer(sample));
    if (!buffer)
        return;
    GST_BUFFER_PTS(buffer) = GST_CLOCK_TIME_NONE;
    GST_BUFFER_DTS(buffer) = GST_CLOCK_TIME_NONE;
    gst_app_src_push_buffer(source, buffer);
}

void Recorder::stop() {
    if (!recording())
        return;
    m_finalizing = true;
    {
        const std::lock_guard lock(m_sourceMutex);
        if (auto *source = std::exchange(m_source, nullptr))
            gst_object_unref(source);
    }
    m_finishDeadline.start();
    if (!gst_element_send_event(m_pipeline, gst_event_new_eos())) {
        finish(tr("Could not finalize the recording."));
        return;
    }
    emit changed();
}

void Recorder::finish(const QString &error) {
    const QString path = std::exchange(m_path, {});
    release();
    m_finishDeadline.stop();
    m_finalizing = false;
    m_error = error;
    const QFileInfo file(path);
    if (!path.isEmpty() && file.size() > 0 && error.isEmpty())
        m_savedPath = path;
    else if (!path.isEmpty() && file.size() == 0)
        QFile::remove(path);
    emit changed();
}

void Recorder::release() {
    ++m_generation;
    {
        const std::lock_guard lock(m_sourceMutex);
        if (auto *source = std::exchange(m_source, nullptr))
            gst_object_unref(source);
    }
    if (!m_pipeline)
        return;
    auto *bus = gst_element_get_bus(m_pipeline);
    gst_bus_set_sync_handler(bus, nullptr, nullptr, nullptr);
    gst_object_unref(bus);
    gst_element_set_state(m_pipeline, GST_STATE_NULL);
    gst_object_unref(std::exchange(m_pipeline, nullptr));
}
