#pragma once

#include <QObject>
#include <QPointer>
#include <QVideoSink>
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
    QString status() const;
    QString audioStatus() const;

    Q_INVOKABLE void setVideoSink(QVideoSink *sink);
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();

signals:
    void changed();

private:
    void acceptFrame(_GstSample *sample);
    void presentFrame();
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
    _GstSample *m_latest = nullptr;
    bool m_frameQueued = false;
};
