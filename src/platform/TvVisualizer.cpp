#include "TvVisualizer.h"

#include "AppPaths.h"
#include "Lighting.h"
#include "PlayerController.h"
#include "TrackModel.h"

#include <QDateTime>
#include <QFile>
#include <QHostAddress>
#include <QHostInfo>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QTcpSocket>
#include <QUrl>
#include <QVariantMap>
#include <QWebSocket>

#include <algorithm>
#include <cmath>

namespace {

// The page's looks, in its own order (LOOKS / NAMES in tv/index.html).
const QStringList kLooks { QStringLiteral("ring"), QStringLiteral("bars"), QStringLiteral("tunnel"), QStringLiteral("warp"),
                           QStringLiteral("plasma"), QStringLiteral("lasers"), QStringLiteral("kaleido"), QStringLiteral("hyper"),
                           QStringLiteral("ledwall"), QStringLiteral("heads"), QStringLiteral("pyro"), QStringLiteral("lasertunnel") };
constexpr double kTau = 6.283185307179586;

} // namespace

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
    const QString look = AppPaths::settings()->value("tv/look", m_look).toString();
    if (kLooks.contains(look))
        m_look = look;
    m_shown = kLooks.contains(m_look) ? int(kLooks.indexOf(m_look)) : 3;
    m_clock.start();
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
            Screen s;
            s.ws = ws;
            const QHostAddress peer = ws->peerAddress();
            bool v4 = false;
            const quint32 ip = peer.toIPv4Address(&v4);
            s.address = v4 ? QHostAddress(ip).toString() : peer.toString();
            m_screens << s;
            m_trackKey.clear();   // the newcomer gets the track at once
            connect(ws, &QWebSocket::textMessageReceived, this, [this, ws](const QString &m) { received(ws, m); });
            connect(ws, &QWebSocket::disconnected, this, [this, ws] {
                m_screens.removeIf([ws](const Screen &s) { return s.ws == ws; });
                ws->deleteLater();
                if (m_screens.isEmpty()) {
                    m_frame.stop();
                    Lighting::instance()->setTvActive(false);
                }
                emit changed();
                emit screensChanged();
            });
        }
        if (!m_screens.isEmpty() && !m_frame.isActive()) {
            Lighting::instance()->setTvActive(true);   // its colour is worked out for the screens too
            m_frame.start();
        }
        emit changed();
        emit screensChanged();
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
    const QList<Screen> screens = m_screens;
    for (const Screen &s : screens)
        s.ws->close();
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

// ---- the looks and the screens --------------------------------------------------------------

QStringList TvVisualizer::looks() const
{
    return kLooks;
}

QString TvVisualizer::shownLook() const
{
    return kLooks.value(m_shown);
}

void TvVisualizer::setLook(const QString &look)
{
    if (look == m_look || (look != QLatin1String("auto") && !kLooks.contains(look)))
        return;
    m_look = look;
    AppPaths::settings()->setValue("tv/look", look);
    if (look != QLatin1String("auto"))
        m_shown = int(kLooks.indexOf(look));
    emit changed();
}

void TvVisualizer::pickLook()
{
    int next = m_shown;
    while (next == m_shown)
        next = QRandomGenerator::global()->bounded(int(kLooks.size()));
    m_shown = next;
    emit changed();
}

QVariantList TvVisualizer::screens() const
{
    QVariantList out;
    for (const Screen &s : m_screens)
        out << QVariantMap { { "id", s.id }, { "name", s.name.isEmpty() ? tr("A screen") : s.name },
                             { "address", s.address }, { "delay", s.delay } };
    return out;
}

TvVisualizer::Screen *TvVisualizer::screen(const QString &id)
{
    for (Screen &s : m_screens)
        if (!id.isEmpty() && s.id == id)
            return &s;
    return nullptr;
}

QString TvVisualizer::delayKey(const Screen &s) const
{
    static const QRegularExpression unsafe(QStringLiteral("[^A-Za-z0-9]"));
    return QStringLiteral("tv/delay/") + QString(s.address + QLatin1Char('_') + s.place).replace(unsafe, QStringLiteral("_"));
}

void TvVisualizer::setScreenDelay(const QString &id, int ms)
{
    Screen *s = screen(id);
    ms = std::clamp(ms, -300, 500);
    if (!s || s->delay == ms)
        return;
    s->delay = ms;
    AppPaths::settings()->setValue(delayKey(*s), ms);
    emit screensChanged();
}

void TvVisualizer::identify(const QString &id)
{
    if (const Screen *s = screen(id))
        s->ws->sendTextMessage(QString::fromUtf8(QJsonDocument(QJsonObject { { "who", s->name } }).toJson(QJsonDocument::Compact)));
}

// What a page says: who it is, and the keys pressed on it (the look, for every screen).
void TvVisualizer::received(QWebSocket *ws, const QString &message)
{
    auto it = std::find_if(m_screens.begin(), m_screens.end(), [ws](const Screen &s) { return s.ws == ws; });
    if (it == m_screens.end() || message.size() > 2048)
        return;
    const QJsonObject m = QJsonDocument::fromJson(message.toUtf8()).object();
    if (m.value("hello").isObject()) {
        const QJsonObject h = m.value("hello").toObject();
        it->id = h.value("id").toString().left(40);
        it->place = h.value("place").toString().left(80);
        it->name = h.value("name").toString().left(80);
        it->delay = std::clamp(AppPaths::settings()->value(delayKey(*it), 0).toInt(), -300, 500);
        emit screensChanged();
    } else if (m.contains("look")) {
        const QString v = m.value("look").toString();
        const int n = int(kLooks.size());
        if (v == QLatin1String("next") || v == QLatin1String("prev"))
            setLook(kLooks.at((m_shown + (v == QLatin1String("next") ? 1 : n - 1)) % n));
        else if (v == QLatin1String("auto"))
            setLook(m_look == QLatin1String("auto") ? kLooks.at(m_shown) : QStringLiteral("auto"));
    }
}

void TvVisualizer::broadcast()
{
    if (!m_player || m_screens.isEmpty())
        return;
    const Lighting *light = Lighting::instance();
    const QList<qreal> spectrum = m_player->spectrum();
    QJsonArray bands;
    for (const qreal v : spectrum)
        bands.append(qRound(std::clamp(double(v), 0.0, 1.0) * 100));
    // The looks' time and turn, and the look itself, kept here so every screen draws the same.
    const qint64 stamp = m_clock.elapsed();
    const double dt = std::clamp((stamp - m_lastFrame) / 1000.0, 0.0, 0.1);
    m_lastFrame = stamp;
    double bass = 0;
    for (int i = 0; i < 5; ++i)
        bass += spectrum.value(i) / 5;
    m_time += dt;
    m_spin = std::fmod(m_spin + dt * (0.05 + bass * 0.6), kTau);
    if (m_look == QLatin1String("auto")
        && ((light->beats() != m_lastBeats && light->beats() % 32 == 0) || (light->dropping() && !m_wasDrop)))
        pickLook();
    m_lastBeats = light->beats();
    m_wasDrop = light->dropping();
    QJsonObject f { { "s", bands }, { "l", qRound(m_player->level() * 100) / 100.0 },
                    { "f", qRound(light->flash() * 100) / 100.0 }, { "c", light->color().name() },
                    { "a", m_player->colorA().name() }, { "b", m_player->colorB().name() }, { "p", m_player->playing() },
                    { "st", light->strobe() }, { "d", light->dropping() }, { "k", qRound(light->kick() * 100) / 100.0 },
                    { "bu", qRound(light->buildUp() * 100) / 100.0 }, { "bp", qRound(light->beatPeriod() * 1000) / 1000.0 },
                    // shown at n (this clock, ms) + w (until the sound card lets it out) + the screen's delay
                    { "n", stamp }, { "w", qRound(light->delay() * 1000) }, { "bn", light->beats() },
                    { "h", qRound(light->hue() * 1000) / 1000.0 }, { "tm", qRound(m_time * 1000) / 1000.0 },
                    { "sp", qRound(m_spin * 1000) / 1000.0 }, { "lk", m_shown },
                    { "au", m_look == QLatin1String("auto") } };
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
    QString text = QString::fromUtf8(QJsonDocument(f).toJson(QJsonDocument::Compact));
    text.chop(1);   // each screen gets its own delay
    for (const Screen &s : std::as_const(m_screens))
        s.ws->sendTextMessage(text + QStringLiteral(",\"dl\":%1}").arg(s.delay));
}
