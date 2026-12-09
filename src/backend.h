#pragma once

#include <QObject>
#include <QPointer>
#include <QVideoSink>
#include <QVideoFrame>
#include <QTimer>
#include <QVariantMap>
#include <QQuickWindow>
#include <atomic>
#include <chrono>
#include <mutex>

#include "recorder.h"

struct _GstElement;
struct _GstSample;
class QProcess;

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(Recorder *recorder READ recorder CONSTANT)
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool live READ live NOTIFY changed)
    Q_PROPERTY(bool audioAvailable READ audioAvailable NOTIFY changed)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY changed)
    Q_PROPERTY(bool smooth READ smooth WRITE setSmooth NOTIFY changed)
    Q_PROPERTY(bool enhanced READ enhanced WRITE setEnhanced NOTIFY changed)
    Q_PROPERTY(int sharpness READ sharpness WRITE setSharpness NOTIFY changed)
    Q_PROPERTY(bool showMetrics READ showMetrics WRITE setShowMetrics NOTIFY changed)
    Q_PROPERTY(QVariantMap metrics READ metrics NOTIFY metricsChanged)
    Q_PROPERTY(int outputFps READ outputFps NOTIFY outputFpsChanged)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString audioStatus READ audioStatus NOTIFY changed)

public:
    explicit Backend(bool demo = false, QObject *parent = nullptr, QString recordingDirectory = {});
    ~Backend() override;

    Recorder *recorder() { return &m_recorder; }
    Q_INVOKABLE void toggleRecording();

    bool active() const { return m_video != nullptr; }
    bool live() const { return m_live; }
    bool audioAvailable() const { return m_audio != nullptr; }
    bool muted() const { return m_muted; }
    void setMuted(bool muted);
    bool smooth() const { return m_effects.load() & Smooth; }
    bool enhanced() const { return m_effects.load() & Enhanced; }
    void setSmooth(bool enabled);
    void setEnhanced(bool enabled);
    int sharpness() const { return m_sharpness.load(); }
    void setSharpness(int strength);
    bool showMetrics() const { return m_showMetrics; }
    void setShowMetrics(bool enabled);
    QVariantMap metrics() const { return m_metrics; }
    int outputFps() const { return m_outputFps; }
    QString status() const;
    QString audioStatus() const;

    Q_INVOKABLE void setGpuDetailSupported(bool supported);
    Q_INVOKABLE void setRenderWindow(QQuickWindow *window);
    Q_INVOKABLE void setVideoSink(QVideoSink *sink);
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();

signals:
    void changed();
    void outputFpsChanged();
    void metricsChanged();

private:
    void acceptFrame(_GstSample *sample);
    void presentFrame();
    using Clock = std::chrono::steady_clock;
    void publish(QVideoFrame frame, Clock::time_point captured);
    void collectMetrics();
    void resetMetrics();
    void setEffect(unsigned effect, bool enabled);

    struct Presentation {
        QVideoFrame first;
        QVideoFrame midpoint;
        Clock::time_point captured;
        Clock::time_point firstCaptured;
        Clock::time_point midpointCaptured;
        unsigned effects = 0;
    };
    enum Effect : unsigned { Smooth = 1, Enhanced = 2, GpuDetail = 4 };
    bool watch(_GstElement *pipeline, bool audio);
    void findAudio(const QString &deviceId);
    void failAudio(const QString &error);

    const bool m_demo;
    const QString m_recordingDirectory;
    Recorder m_recorder;
    QByteArray m_audioDevice;
    bool m_live = false;
    bool m_muted = false;
    unsigned m_generation = 0;
    QString m_error;
    QString m_audioError;
    QPointer<QVideoSink> m_sink;
    QProcess *m_probe = nullptr;
    _GstElement *m_video = nullptr;
    _GstElement *m_audio = nullptr;

    std::mutex m_frameMutex;
    Presentation m_latest;
    std::atomic<unsigned> m_effects{0};
    // This history belongs to the streaming thread while the pipeline is playing.
    QVideoFrame m_previousFrame;
    unsigned m_previousEffects = 0;
    Clock::time_point m_previousCaptured;

    struct RenderStamp {
        quint64 serial = 0;
        Clock::time_point captured;
    };
    bool m_showMetrics = false;
    QVariantMap m_metrics;
    QTimer m_metricsTimer;
    Clock::time_point m_metricsWindow;
    std::atomic<int> m_captureCount{0};
    std::atomic<int> m_sharpness{70};
    std::mutex m_metricsMutex;
    RenderStamp m_pendingRender;
    RenderStamp m_syncedRender;
    quint64 m_lastRender = 0;
    int m_renderCount = 0;
    std::chrono::microseconds m_renderLatency{0};

    QTimer m_midpointTimer;
    QVideoFrame m_midpoint;
    Clock::time_point m_midpointCaptured;
    Clock::time_point m_fpsWindow;
    int m_frameCount = 0;
    int m_outputFps = 0;
    bool m_frameQueued = false;
};
