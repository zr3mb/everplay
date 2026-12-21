#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTcpServer>
#include <QTimer>
#include <QVariantList>
#include <QWebSocketServer>
#include <QtQml/qqmlregistration.h>

class PlayerController;
class QQmlEngine;
class QJSEngine;
class QTcpSocket;
class QWebSocket;

// A full-screen visualizer for a TV or any screen on the home network: Everplay serves a web page on
// http://<this computer>:47820 that draws the music — the spectrum, the beat, the lighting's colour, the cover
// and the title — from what it sends 60 times a second over a WebSocket on the same port. Off by default:
// while it's on, anyone on the network can open the page and see what plays.
// Every screen shows the same look at the same moment: Everplay picks the look (or changes it with the music)
// and stamps each frame with its own clock, and the pages show it when the sound card lets that music out, plus
// each screen's own delay (a TV's picture lags), set in the settings.
class TvVisualizer : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(QString url READ url NOTIFY changed)
    Q_PROPERTY(int viewers READ viewers NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // "auto" (a new look every 32 beats and on every drop) or one of `looks`.
    Q_PROPERTY(QString look READ look WRITE setLook NOTIFY changed)
    Q_PROPERTY(QStringList looks READ looks CONSTANT)
    Q_PROPERTY(QString shownLook READ shownLook NOTIFY changed)
    // The screens watching: { id, name, address, delay } each.
    Q_PROPERTY(QVariantList screens READ screens NOTIFY screensChanged)   // apart: the look changes with the beat

public:
    static constexpr quint16 kPort = 47820;

    static TvVisualizer *instance();
    static TvVisualizer *create(QQmlEngine *, QJSEngine *);

    void attach(PlayerController *player);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QString url() const;
    int viewers() const { return int(m_screens.size()); }
    QString error() const { return m_error; }
    QString look() const { return m_look; }
    void setLook(const QString &look);
    QStringList looks() const;
    QString shownLook() const;
    QVariantList screens() const;

    // A screen shows its picture this many ms later (+) or earlier (-) than the sound; kept per screen.
    Q_INVOKABLE void setScreenDelay(const QString &id, int ms);
    // Shows the screen's name big on it, to tell the screens apart.
    Q_INVOKABLE void identify(const QString &id);

signals:
    void changed();
    void screensChanged();

private:
    explicit TvVisualizer(QObject *parent = nullptr);

    struct Screen
    {
        QWebSocket *ws = nullptr;
        QString id;        // the page's own, one per tab
        QString place;     // the browser and the monitor it is on: the delay is kept by it, with the address
        QString name;
        QString address;
        int delay = 0;
    };

    void start();
    void stop();
    void serve(QTcpSocket *socket);
    void broadcast();
    void received(QWebSocket *ws, const QString &message);
    void pickLook();
    Screen *screen(const QString &id);
    QString delayKey(const Screen &s) const;

    QPointer<PlayerController> m_player;
    bool m_enabled = false;
    QTcpServer m_http;
    QWebSocketServer m_ws;
    QList<Screen> m_screens;
    QTimer m_frame;
    QString m_error;
    QString m_trackKey;   // the track last described to the screens
    qint64 m_infoAt = 0;

    QString m_look = QStringLiteral("auto");
    int m_shown = 3;      // the look on the screens now
    QElapsedTimer m_clock;   // the time the frames are stamped with
    qint64 m_lastFrame = 0;
    double m_time = 0;    // the looks' own time and turn, the same on every screen
    double m_spin = 0;
    int m_lastBeats = 0;
    bool m_wasDrop = false;
};
