#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <QTimer>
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
class TvVisualizer : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(QString url READ url NOTIFY changed)
    Q_PROPERTY(int viewers READ viewers NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    static constexpr quint16 kPort = 47820;

    static TvVisualizer *instance();
    static TvVisualizer *create(QQmlEngine *, QJSEngine *);

    void attach(PlayerController *player);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QString url() const;
    int viewers() const { return int(m_clients.size()); }
    QString error() const { return m_error; }

signals:
    void changed();

private:
    explicit TvVisualizer(QObject *parent = nullptr);

    void start();
    void stop();
    void serve(QTcpSocket *socket);
    void broadcast();

    QPointer<PlayerController> m_player;
    bool m_enabled = false;
    QTcpServer m_http;
    QWebSocketServer m_ws;
    QList<QWebSocket *> m_clients;
    QTimer m_frame;
    QString m_error;
    QString m_trackKey;   // the track last described to the screens
    qint64 m_infoAt = 0;
};
