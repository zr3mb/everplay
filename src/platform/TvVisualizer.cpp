#include "TvVisualizer.h"

#include "AppPaths.h"
#include "Lighting.h"
#include "PlayerController.h"
#include "TrackModel.h"

#include <QDateTime>
#include <QFile>
#include <QHostInfo>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QSettings>
#include <QTcpSocket>
#include <QUrl>
#include <QWebSocket>

#include <algorithm>

TvVisualizer *TvVisualizer::instance()
{
    static TvVisualizer *inst = new TvVisualizer;
    return inst;
}

TvVisualizer *TvVisualizer::create(QQmlEngine *, QJSEngine *)
{
    TvVisualizer *t = instance();
    QJSEngine::setObjectOwnership(t, QJSEngine::CppOwnership);
    return t;
}

TvVisualizer::TvVisualizer(QObject *parent)
    : QObject(parent)
    , m_ws(QStringLiteral("Everplay"), QWebSocketServer::NonSecureMode)
{
    m_enabled = AppPaths::settings()->value("tv/enabled", false).toBool();
    m_frame.setInterval(16);   // 60 frames a second: a kick reaches the screen within one
    m_frame.setTimerType(Qt::PreciseTimer);
    connect(&m_frame, &QTimer::timeout, this, &TvVisualizer::broadcast);

    connect(&m_http, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *socket = m_http.nextPendingConnection()) {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { serve(socket); });
        }
    });
    connect(&m_ws, &QWebSocketServer::newConnection, this, [this] {
        while (QWebSocket *ws = m_ws.nextPendingConnection()) {
            m_clients << ws;
            m_trackKey.clear();   // the newcomer gets the track at once
            connect(ws, &QWebSocket::disconnected, this, [this, ws] {
                m_clients.removeAll(ws);
                ws->deleteLater();
                if (m_clients.isEmpty()) {
                    m_frame.stop();
                    Lighting::instance()->setTvActive(false);
                }
                emit changed();
            });
        }
        if (!m_clients.isEmpty() && !m_frame.isActive()) {
            Lighting::instance()->setTvActive(true);   // its colour is worked out for the screens too
            m_frame.start();
        }
        emit changed();
    });
}

void TvVisualizer::attach(PlayerController *player)
{
    m_player = player;
    if (m_enabled)
        start();
}

void TvVisualizer::setEnabled(bool on)
{
    if (on == m_enabled)
        return;
    m_enabled = on;
    AppPaths::settings()->setValue("tv/enabled", on);
    on ? start() : stop();
    emit changed();
}

void TvVisualizer::start()
{
    if (m_http.isListening())
        return;
    if (!m_http.listen(QHostAddress::Any, kPort)) {
        m_error = m_http.errorString();
        emit changed();
        return;
    }
    m_error.clear();
    emit changed();
}

void TvVisualizer::stop()
{
    m_http.close();
    for (QWebSocket *ws : QList<QWebSocket *>(m_clients))
        ws->close();
    m_error.clear();
}

QString TvVisualizer::url() const
{
    if (!m_http.isListening())
        return {};
    // The address the TV reaches this computer at: a home-network one on a working, physical connection.
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
        const auto flags = i.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack) || i.type() == QNetworkInterface::Virtual)
            continue;
        for (const QNetworkAddressEntry &e : i.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && e.ip().isPrivateUse())
                return QStringLiteral("http://%1:%2/").arg(e.ip().toString()).arg(kPort);
    }
    return QStringLiteral("http://%1:%2/").arg(QHostInfo::localHostName()).arg(kPort);
}

// One request on the port: the page, the cover of what plays, or the WebSocket the page opens.
void TvVisualizer::serve(QTcpSocket *socket)
{
    const QByteArray head = socket->peek(16 * 1024);
    if (!head.contains("\r\n\r\n")) {
        if (head.size() >= 16 * 1024)
            socket->abort();
        return;   // the rest of the request is on its way
    }
    if (head.toLower().contains("upgrade: websocket")) {
        socket->disconnect();   // the WebSocket server takes the socket over, request and all
        socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);   // frames go out at once, not gathered (Nagle)
        m_ws.handleConnection(socket);
        return;
    }
    socket->disconnect(this);
    socket->readAll();
    const QByteArray path = head.left(head.indexOf("\r\n")).split(' ').value(1);
    QByteArray body, type = "text/html; charset=utf-8";
    if (path == "/" || path.startsWith("/?")) {
        QFile page(QStringLiteral(":/tv/index.html"));
        if (page.open(QIODevice::ReadOnly))
            body = page.readAll();
    } else if (path.startsWith("/cover") && m_player && m_player->currentTrack()) {
        // Only the cover of what plays now, from the library's own files.
        const QUrl cover(m_player->currentTrack()->cover);
        QFile file(cover.toLocalFile());
        if (cover.isLocalFile() && file.open(QIODevice::ReadOnly)) {
            body = file.readAll();
            type = cover.path().endsWith(QLatin1String(".png"), Qt::CaseInsensitive) ? "image/png" : "image/jpeg";
        }
    }
    const QByteArray status = body.isEmpty() ? "404 Not Found" : "200 OK";
    socket->write("HTTP/1.1 " + status + "\r\nContent-Type: " + type + "\r\nContent-Length: "
                  + QByteArray::number(body.size()) + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + body);
    socket->disconnectFromHost();
}

void TvVisualizer::broadcast()
{
    if (!m_player || m_clients.isEmpty())
        return;
    const Lighting *light = Lighting::instance();
    QJsonArray bands;
    for (const qreal v : m_player->spectrum())
        bands.append(qRound(std::clamp(double(v), 0.0, 1.0) * 100));
    QJsonObject f { { "s", bands }, { "l", qRound(m_player->level() * 100) / 100.0 },
                    { "f", qRound(light->flash() * 100) / 100.0 }, { "c", light->color().name() },
                    { "a", m_player->colorA().name() }, { "b", m_player->colorB().name() }, { "p", m_player->playing() },
                    { "st", light->strobe() }, { "d", light->dropping() }, { "k", qRound(light->kick() * 100) / 100.0 },
                    { "bu", qRound(light->buildUp() * 100) / 100.0 }, { "bp", qRound(light->beatPeriod() * 1000) / 1000.0 } };
    // The track when it changes, and every few seconds for a screen that missed it.
    const Track *t = m_player->currentTrack();
    const QString key = t ? t->id + t->cover : QString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (key != m_trackKey || now - m_infoAt > 5000) {
        m_trackKey = key;
        m_infoAt = now;
        QString cover = t ? t->cover : QString();
        if (cover.startsWith(QLatin1String("file:")))
            cover = QStringLiteral("/cover?") + QString::number(qHash(cover));   // a new address for each cover
        else if (!cover.startsWith(QLatin1String("http")))
            cover.clear();
        f.insert("t", t ? t->title : QString());
        f.insert("r", t ? t->artist : QString());
        f.insert("cv", cover);
    }
    const QString text = QString::fromUtf8(QJsonDocument(f).toJson(QJsonDocument::Compact));
    for (QWebSocket *ws : std::as_const(m_clients))
        ws->sendTextMessage(text);
}
