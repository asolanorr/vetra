#pragma once

#include <QObject>
#include <QTimer>
#include <mutex>

struct _GstElement;
struct _GstSample;

class Recorder : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool recording READ recording NOTIFY changed)
    Q_PROPERTY(bool finalizing READ finalizing NOTIFY changed)
    Q_PROPERTY(bool hasError READ hasError NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)

public:
    explicit Recorder(QObject *parent = nullptr);
    ~Recorder() override;

    void start(const QString &directory, const QByteArray &audioDevice, bool demo);
    void stop();
    void push(_GstSample *sample);

    bool recording() const { return m_pipeline && !m_finalizing; }
    bool finalizing() const { return m_finalizing; }
    bool hasError() const { return !m_error.isEmpty(); }
    QString status() const;
    QString savedPath() const { return m_savedPath; }

signals:
    void changed();

private:
    void finish(const QString &error);
    void release();

    _GstElement *m_pipeline = nullptr;
    _GstElement *m_source = nullptr;
    std::mutex m_sourceMutex;
    bool m_configured = false;
    bool m_finalizing = false;
    bool m_hasAudio = false;
    unsigned m_generation = 0;
    QString m_path;
    QString m_savedPath;
    QString m_error;
    QTimer m_finishDeadline;
};
