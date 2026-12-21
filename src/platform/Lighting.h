#pragma once

#include <QByteArray>
#include <QColor>
#include <QElapsedTimer>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTcpSocket>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

class PlayerController;
class QQmlEngine;
class QJSEngine;

// RGB lighting that follows the music: one colour, worked out 30 times a second from what plays (the beat, the
// spectrum, the cover's colours), sent to every RGB device on the computer.
// - OpenRGB (openrgb.org) with its SDK server on: AIO coolers, motherboards, RAM, graphics cards, fans,
//   keyboards and mice of most brands. Its network protocol (version 0) on port 6742.
// - Razer Chroma (Windows, Razer Synapse running): Razer keyboards, mice, mousepads, headsets and Chroma
//   Connect devices, through the Chroma SDK's REST server on localhost:54235.
// The TV visualizer (TvVisualizer) shows the same colour.
class Lighting : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY settingsChanged)
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY settingsChanged)   // "cover" | "spectrum" | "rave"
    Q_PROPERTY(double brightness READ brightness WRITE setBrightness NOTIFY settingsChanged)
    Q_PROPERTY(bool openRgb READ openRgb WRITE setOpenRgb NOTIFY settingsChanged)
    Q_PROPERTY(QString openRgbHost READ openRgbHost WRITE setOpenRgbHost NOTIFY settingsChanged)
    Q_PROPERTY(bool chroma READ chroma WRITE setChroma NOTIFY settingsChanged)
    Q_PROPERTY(bool chromaAvailable READ chromaAvailable CONSTANT)
    Q_PROPERTY(QString openRgbStatus READ openRgbStatus NOTIFY statusChanged)
    Q_PROPERTY(QString chromaStatus READ chromaStatus NOTIFY statusChanged)
    Q_PROPERTY(QColor color READ color NOTIFY colorChanged)

public:
    static Lighting *instance();
    static Lighting *create(QQmlEngine *, QJSEngine *);

    void attach(PlayerController *player);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QString mode() const { return m_mode; }
    void setMode(const QString &mode);
    double brightness() const { return m_brightness; }
    void setBrightness(double b);
    bool openRgb() const { return m_openRgb; }
    void setOpenRgb(bool on);
    QString openRgbHost() const { return m_host; }
    void setOpenRgbHost(const QString &host);
    bool chroma() const { return m_chroma; }
    void setChroma(bool on);
    bool chromaAvailable() const;
    QString openRgbStatus() const;
    QString chromaStatus() const;

    QColor color() const { return m_color; }
    double flash() const { return m_flash; }   // 1 on a beat, fading to 0
    // The TV visualizer is watched: the colour is worked out even with the RGB devices off.
    void setTvActive(bool on);

signals:
    void settingsChanged();
    void statusChanged();
    void colorChanged();

private:
    explicit Lighting(QObject *parent = nullptr);

    void updateRunning();
    void tick();
    QColor compute(double dt);

    // OpenRGB
    struct Controller { quint32 index = 0; quint16 leds = 0; QString name; };
    void openRgbConnect();
    void openRgbRead();
    void openRgbSend(quint32 device, quint32 packet, const QByteArray &payload = {});
    void openRgbPacket(quint32 device, quint32 packet, const QByteArray &data);
    void openRgbFrame(const QColor &c);

    // Razer Chroma
    void chromaConnect();
    void chromaFrame(const QColor &c);
    void chromaClose();

    QPointer<PlayerController> m_player;
    bool m_enabled = false;
    QString m_mode = QStringLiteral("cover");
    double m_brightness = 1.0;
    bool m_openRgb = true;
    QString m_host = QStringLiteral("127.0.0.1");
    bool m_chroma = true;
    bool m_tvActive = false;

    QTimer m_timer;
    QElapsedTimer m_clock;
    QColor m_color;
    double m_flash = 0;
    double m_bassAverage = 0;
    double m_hue = 0;
    qint64 m_lastBeat = 0;

    QTcpSocket m_socket;
    QTimer m_retry;
    QByteArray m_buffer;
    QList<Controller> m_controllers;
    int m_pending = -1;            // controllers still being described, -1 = not asked
    bool m_openRgbReady = false;
    QString m_openRgbError;
    QColor m_sentOpenRgb;

    QNetworkAccessManager m_net;
    QString m_chromaUri;           // the session's address, empty = no session
    bool m_chromaStarting = false;
    QString m_chromaError;
    QTimer m_chromaBeat;           // the Chroma SDK ends a session left quiet for 15 s
    QElapsedTimer m_chromaClock;
    QColor m_sentChroma;
};
