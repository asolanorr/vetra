#pragma once

#include <QObject>
#include <QPointer>
#include <QVideoSink>
#include <QVideoFrame>
#include <QTimer>
#include <atomic>
#include <chrono>
#include <mutex>

struct _GstElement;
struct _GstSample;
class QProcess;

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool live READ live NOTIFY changed)
    Q_PROPERTY(bool audioAvailable READ audioAvailable NOTIFY changed)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY changed)
    Q_PROPERTY(bool smooth READ smooth WRITE setSmooth NOTIFY changed)
    Q_PROPERTY(bool enhanced READ enhanced WRITE setEnhanced NOTIFY changed)
    Q_PROPERTY(int outputFps READ outputFps NOTIFY outputFpsChanged)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString audioStatus READ audioStatus NOTIFY changed)

public:
    explicit Backend(bool demo = false, QObject *parent = nullptr);
    ~Backend() override;

    bool active() const { return m_video != nullptr; }
    bool live() const { return m_live; }
    bool audioAvailable() const { return m_audio != nullptr; }
    bool muted() const { return m_muted; }
    void setMuted(bool muted);
    bool smooth() const { return m_effects.load() & Smooth; }
    bool enhanced() const { return m_effects.load() & Enhanced; }
    void setSmooth(bool enabled);
    void setEnhanced(bool enabled);
    int outputFps() const { return m_outputFps; }
    QString status() const;
    QString audioStatus() const;

    Q_INVOKABLE void setGpuDetailSupported(bool supported);
    Q_INVOKABLE void setVideoSink(QVideoSink *sink);
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();

signals:
    void changed();
    void outputFpsChanged();

private:
    void acceptFrame(_GstSample *sample);
    void presentFrame();
    void publish(QVideoFrame frame);
    void setEffect(unsigned effect, bool enabled);

    using Clock = std::chrono::steady_clock;
    struct Presentation {
        QVideoFrame first;
        QVideoFrame midpoint;
        Clock::time_point captured;
        unsigned effects = 0;
    };
    enum Effect : unsigned { Smooth = 1, Enhanced = 2, GpuDetail = 4 };
    bool watch(_GstElement *pipeline, bool audio);
    void findAudio(const QString &deviceId);
    void failAudio(const QString &error);

    const bool m_demo;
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

    QTimer m_midpointTimer;
    QVideoFrame m_midpoint;
    Clock::time_point m_fpsWindow;
    int m_frameCount = 0;
    int m_outputFps = 0;
    bool m_frameQueued = false;
};
