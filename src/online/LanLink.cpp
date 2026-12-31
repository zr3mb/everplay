#include "LanLink.h"

#include "AppPaths.h"

#include <QDateTime>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMessageAuthenticationCode>
#include <QNetworkInterface>
#include <QSettings>
#include <QTcpSocket>
#include <QUrl>
#include <QUuid>
#include <QWebSocket>
#include <QWebSocketCorsAuthenticator>

#include <algorithm>
#include <utility>

namespace {

constexpr int kBeaconMs = 4'000;
constexpr qint64 kSeenMs = 14'000;     // a computer silent for this long is gone
constexpr qint64 kLinkMs = 9'000;      // a link silent for this long is dead
constexpr int kMaxLinks = 16;
constexpr quint64 kMaxMessage = 512 * 1024;

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }
QString randomText() { return QUuid::createUuid().toString(QUuid::Id128) + QUuid::createUuid().toString(QUuid::Id128); }
QString cleanName(const QString &name) { return name.simplified().left(60); }

bool debug()
{
    static const bool on = qEnvironmentVariableIsSet("EVERPLAY_ONLINE_DEBUG");
    return on;
}

} // namespace

LanLink *LanLink::instance()
{
    static LanLink *inst = new LanLink;
    return inst;
}

LanLink *LanLink::create(QQmlEngine *, QJSEngine *)
{
    LanLink *l = instance();
    QJSEngine::setObjectOwnership(l, QJSEngine::CppOwnership);
    return l;
}

LanLink::LanLink(QObject *parent)
    : QObject(parent)
    , m_accountKey(randomText())
    , m_server(QStringLiteral("Everplay"), QWebSocketServer::NonSecureMode)
{
    QSettings *settings = AppPaths::settings();
    m_enabled = settings->value("lan/enabled", true).toBool();
    m_id = settings->value("lan/id").toString();
    if (m_id.isEmpty()) {
        m_id = QUuid::createUuid().toString(QUuid::Id128);
        settings->setValue("lan/id", m_id);
    }
    const QVariantMap saved = settings->value("lan/paired").toMap();
    for (auto it = saved.cbegin(); it != saved.cend(); ++it) {
        const QStringList v = it->toStringList();
        if (v.size() == 2 && !v.first().isEmpty())
            m_secrets.insert(it.key(), { v.at(0), v.at(1) });
    }

    connect(&m_udp, &QUdpSocket::readyRead, this, &LanLink::readBeacons);
    m_beaconTimer.setInterval(kBeaconMs);
    connect(&m_beaconTimer, &QTimer::timeout, this, &LanLink::beacon);
    m_beatTimer.setInterval(2'000);
    connect(&m_beatTimer, &QTimer::timeout, this, &LanLink::beat);

    // A page open in a browser could reach this port too; a browser always says which page asks.
    connect(&m_server, &QWebSocketServer::originAuthenticationRequired, this, [](QWebSocketCorsAuthenticator *a) {
        a->setAllowed(a->origin().isEmpty());
    });
    connect(&m_server, &QWebSocketServer::newConnection, this, [this] {
        while (QWebSocket *ws = m_server.nextPendingConnection()) {
            if (m_links.size() >= kMaxLinks) {
                ws->abort();
                ws->deleteLater();
                continue;
            }
            add(ws, {});
        }
    });
}

void LanLink::start(const QString &name)
{
    m_name = cleanName(name);
    m_started = true;
    if (m_enabled)
        open();
}

void LanLink::setEnabled(bool on)
{
    if (on == m_enabled)
        return;
    m_enabled = on;
    AppPaths::settings()->setValue("lan/enabled", on);
    if (m_started)
        on ? open() : close();
    emit changed();
}

void LanLink::open()
{
    // Another Everplay on this computer (a developer's build) may have the port: any free one does, the
    // broadcast says which.
    if (!m_server.isListening() && !m_server.listen(QHostAddress::AnyIPv4, kLinkPort))
        m_server.listen(QHostAddress::AnyIPv4, 0);
    if (m_udp.state() != QAbstractSocket::BoundState
        && !m_udp.bind(QHostAddress::AnyIPv4, kBeaconPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
        qWarning("lan: can't listen for other computers: %s", qPrintable(m_udp.errorString()));
    m_beaconTimer.start();
    m_beatTimer.start();
    beacon();
}

void LanLink::close()
{
    m_beaconTimer.stop();
    m_beatTimer.stop();
    m_udp.close();
    m_server.close();
    const QList<Link> links = m_links;
    for (const Link &l : links)
        l.ws->close();
    m_seen.clear();
}

// ---- finding ------------------------------------------------------------------------

void LanLink::beacon()
{
    const QByteArray data = QJsonDocument(QJsonObject {
        { "everplay", 1 }, { "id", m_id }, { "name", m_name }, { "device", m_device }, { "port", m_server.serverPort() },
    }).toJson(QJsonDocument::Compact);
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
        if (!i.flags().testFlag(QNetworkInterface::IsUp) || !i.flags().testFlag(QNetworkInterface::CanBroadcast))
            continue;
        for (const QNetworkAddressEntry &e : i.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && !e.broadcast().isNull())
                m_udp.writeDatagram(data, e.broadcast(), kBeaconPort);
    }
    bool gone = false;
    const qint64 now = nowMs();
    m_seen.removeIf([now, &gone](auto it) {
        const bool old = now - it->at > kSeenMs;
        gone = gone || old;
        return old;
    });
    if (gone)
        emit changed();
}

void LanLink::readBeacons()
{
    while (m_udp.hasPendingDatagrams()) {
        QByteArray data(int(std::clamp<qint64>(m_udp.pendingDatagramSize(), 0, 2048)), Qt::Uninitialized);
        QHostAddress from;
        const qint64 n = m_udp.readDatagram(data.data(), data.size(), &from);
        const QJsonObject o = QJsonDocument::fromJson(data.left(std::max<qint64>(0, n))).object();
        const QString id = o.value("id").toString();
        const int port = o.value("port").toInt();
        if (o.value("everplay").toInt() < 1 || id.isEmpty() || id.size() > 64 || id == m_id || port <= 0 || port > 65535)
            continue;
        const bool fresh = !m_seen.contains(id);
        if (fresh && m_seen.size() >= 64)
            continue;
        Seen &s = m_seen[id];
        const QString name = cleanName(o.value("name").toString()), device = o.value("device").toString().left(64);
        const bool differs = fresh || s.name != name || s.device != device;
        s = { name, device, from, quint16(port), nowMs(), s.beacons + 1 };
        if (fresh)
            beacon();   // it hears of this computer at once, too
        if (differs)
            emit changed();
        // One of the two opens the link. If its firewall or ours is in the way, the other tries a little later.
        const bool known = !secretsFor(id, device, true).isEmpty();
        const bool there = std::any_of(m_links.cbegin(), m_links.cend(), [&](const Link &l) { return l.id == id; });
        if (known && !there && (m_id < id || m_seen.value(id).beacons % 4 == 3))
            dial(id, false);
    }
}

QVariantList LanLink::found() const
{
    QVariantList out;
    for (auto it = m_seen.cbegin(); it != m_seen.cend(); ++it) {
        // A device of the account links by itself (or is played through the server).
        if (isLinked(it.key()) || (!it->device.isEmpty() && m_accountKeys.contains(it->device)))
            continue;
        const bool waiting = std::any_of(m_links.cbegin(), m_links.cend(),
                                         [&](const Link &l) { return l.id == it.key() && l.pairing; });
        out << QVariantMap { { "id", it.key() }, { "name", it->name }, { "waiting", waiting } };
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("name").toString() < b.toMap().value("name").toString();
    });
    return out;
}

// ---- linking ------------------------------------------------------------------------

void LanLink::connectTo(const QString &id)
{
    dial(id, true);
    emit changed();
}

void LanLink::dial(const QString &id, bool pairing)
{
    const auto it = m_seen.constFind(id);
    if (it == m_seen.cend() || isLinked(id) || m_links.size() >= kMaxLinks)
        return;
    for (const Link &l : std::as_const(m_links))
        if (l.id == id && l.outgoing)
            return;   // on its way
    QUrl url;
    url.setScheme(QStringLiteral("ws"));
    url.setHost(it->address.toString());
    url.setPort(it->port);
    auto *ws = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    Link link;
    link.outgoing = true;
    link.pairing = pairing;
    link.id = id;
    link.name = it->name;
    link.device = it->device;
    add(ws, link);
    ws->open(url);
}

void LanLink::add(QWebSocket *ws, Link link)
{
    ws->setMaxAllowedIncomingMessageSize(kMaxMessage);
    ws->setMaxAllowedIncomingFrameSize(kMaxMessage);
    link.ws = ws;
    link.nonce = randomText();
    link.heardAt = nowMs();
    m_links << link;
    connect(ws, &QWebSocket::textMessageReceived, this, [this, ws](const QString &text) { onText(ws, text); });
    connect(ws, &QWebSocket::disconnected, this, [this, ws] {
        const Link *l = of(ws);
        const bool was = l && l->ready;
        if (debug() && l)
            qInfo("lan: link with %s closed", qPrintable(l->name));
        m_links.removeIf([ws](const Link &l) { return l.ws == ws; });
        if (m_request == ws) {
            m_request.clear();
            emit requestChanged();
        }
        ws->deleteLater();
        if (was)
            emit linkedChanged();
        emit changed();
    });
    auto hello = [this, ws] {
        if (const Link *l = of(ws))
            write(ws, { { "t", "hello" }, { "id", m_id }, { "name", m_name }, { "device", m_device }, { "nonce", l->nonce } });
    };
    if (link.outgoing)
        connect(ws, &QWebSocket::connected, this, hello);
    else
        hello();
}

LanLink::Link *LanLink::of(QWebSocket *ws)
{
    const auto it = std::find_if(m_links.begin(), m_links.end(), [ws](const Link &l) { return l.ws == ws; });
    return it == m_links.end() ? nullptr : &*it;
}

LanLink::Link *LanLink::ready(const QString &id)
{
    const auto it = std::find_if(m_links.begin(), m_links.end(), [&id](const Link &l) { return l.ready && l.id == id; });
    return it == m_links.end() ? nullptr : &*it;
}

void LanLink::write(QWebSocket *ws, const QJsonObject &message)
{
    ws->sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
}

// What this computer and that one may both know. Both sides of a link sign with the key of the side that was
// called: its account key came to the caller through the server.
QStringList LanLink::secretsFor(const QString &id, const QString &device, bool outgoing) const
{
    QStringList out;
    if (const auto it = m_secrets.constFind(id); it != m_secrets.cend())
        out << it->first;
    if (!device.isEmpty() && m_accountKeys.contains(device)) {
        const QString key = outgoing ? m_accountKeys.value(device) : m_accountKey;
        if (!key.isEmpty())
            out << key;
    }
    return out;
}

QString LanLink::sign(const QString &secret, const QString &nonce, const QString &signer) const
{
    return QString::fromLatin1(QMessageAuthenticationCode::hash((nonce + QLatin1Char('|') + signer).toUtf8(), secret.toUtf8(),
                                                                QCryptographicHash::Sha256).toHex());
}

void LanLink::saveSecret(const QString &id, const QString &name, const QString &secret)
{
    m_secrets.insert(id, { secret, name });
    QVariantMap out;
    for (auto it = m_secrets.cbegin(); it != m_secrets.cend(); ++it)
        out.insert(it.key(), QStringList { it->first, it->second });
    AppPaths::settings()->setValue("lan/paired", out);
}

// hello (both) -> the caller: proof, or "pair" when the person asked for the link and there's no secret yet
//              -> the called: proof back (linked), or "paired" with a new secret once the person allows it.
void LanLink::onText(QWebSocket *ws, const QString &text)
{
    Link *l = of(ws);
    if (!l)
        return;
    const QJsonObject m = QJsonDocument::fromJson(text.toUtf8()).object();
    const QString t = m.value("t").toString();
    if (!l->ready || t != QLatin1String("hello"))
        l->heardAt = nowMs();
    if (l->ready) {
        if (t == QLatin1String("ping")) {
            write(ws, { { "t", "pong" }, { "c", m.value("c") }, { "now", double(nowMs()) } });
        } else if (t == QLatin1String("pong")) {
            const qint64 rtt = nowMs() - qint64(m.value("c").toDouble());
            // The best measurement is forgotten slowly, so a clock that drifts or is set doesn't stay wrong.
            if (rtt >= 0 && (l->bestRtt < 0 || rtt <= l->bestRtt + ++l->pings / 15)) {
                l->bestRtt = rtt;
                l->pings = 0;
                l->offset = qint64(m.value("now").toDouble()) + rtt / 2 - nowMs();
            }
        } else if (t == QLatin1String("msg")) {
            QJsonObject body = m.value("m").toObject();
            if (body.contains(QLatin1String("at")))
                body["at"] = body.value("at").toDouble() - double(l->offset);
            emit received(l->id, body);
        }
        return;
    }

    if (t == QLatin1String("hello") && l->theirNonce.isEmpty()) {
        const QString id = m.value("id").toString();
        l->theirNonce = m.value("nonce").toString();
        if (id.isEmpty() || id.size() > 64 || id == m_id || l->theirNonce.size() < 32 || (l->outgoing && id != l->id)) {
            ws->close();
            return;
        }
        l->id = id;
        l->name = cleanName(m.value("name").toString());
        l->device = m.value("device").toString().left(64);
        if (!l->outgoing)
            return;   // the caller goes first
        const QStringList secrets = secretsFor(id, l->device, true);
        if (!secrets.isEmpty()) {
            QJsonArray proofs;
            for (const QString &s : secrets)
                proofs.append(sign(s, l->theirNonce, m_id));
            write(ws, { { "t", "proof" }, { "proofs", proofs } });
        } else if (l->pairing) {
            write(ws, { { "t", "pair" } });
        } else {
            ws->close();
        }
    } else if (t == QLatin1String("proof") && !l->theirNonce.isEmpty()) {
        const QJsonArray proofs = m.value("proofs").toArray();
        const QStringList secrets = secretsFor(l->id, l->device, l->outgoing);
        for (const QString &s : secrets) {
            if (!proofs.contains(sign(s, l->nonce, l->id)))
                continue;
            if (!l->outgoing)
                write(ws, { { "t", "proof" }, { "proofs", QJsonArray { sign(s, l->theirNonce, m_id) } } });
            makeReady(ws);
            return;
        }
        if (l->outgoing)
            ws->close();
        else
            write(ws, { { "t", "unknown" } });   // forgotten here
    } else if (t == QLatin1String("unknown") && l->outgoing) {
        if (l->pairing)
            write(ws, { { "t", "pair" } });
        else
            ws->close();
    } else if (t == QLatin1String("pair") && !l->outgoing && !l->theirNonce.isEmpty()) {
        if (m_request && m_request != ws) {
            write(ws, { { "t", "denied" } });   // one question at a time
            return;
        }
        m_request = ws;
        emit requestChanged();
    } else if (t == QLatin1String("paired") && l->outgoing && l->pairing) {
        const QString secret = m.value("secret").toString();
        if (secret.size() < 32) {
            ws->close();
            return;
        }
        saveSecret(l->id, l->name, secret);
        makeReady(ws);
    } else if (t == QLatin1String("denied") && l->outgoing) {
        emit refused(l->name);
        ws->close();
    }
}

void LanLink::makeReady(QWebSocket *ws)
{
    Link *l = of(ws);
    l->ready = true;
    l->pairing = false;
    l->heardAt = nowMs();
    const QString id = l->id;
    if (debug())
        qInfo("lan: linked with %s (%s)", qPrintable(l->name), l->outgoing ? "called" : "was called");
    // Both may have called at once: the newest link stays.
    QList<QWebSocket *> old;
    for (const Link &other : std::as_const(m_links))
        if (other.ws != ws && other.ready && other.id == id)
            old << other.ws;
    for (QWebSocket *o : old)
        o->close();
    write(ws, { { "t", "ping" }, { "c", double(nowMs()) } });
    emit linkedChanged();
    emit changed();
}

QString LanLink::requestName() const
{
    if (!m_request)
        return {};
    for (const Link &l : m_links)
        if (l.ws == m_request)
            return l.name.isEmpty() ? tr("A computer") : l.name;
    return {};
}

void LanLink::answer(bool allow)
{
    QWebSocket *ws = m_request;
    m_request.clear();
    emit requestChanged();
    const Link *l = ws ? of(ws) : nullptr;
    if (!l)
        return;
    if (!allow) {
        write(ws, { { "t", "denied" } });
        return;
    }
    const QString secret = randomText();
    saveSecret(l->id, l->name, secret);
    write(ws, { { "t", "paired" }, { "secret", secret } });
    makeReady(ws);
}

void LanLink::beat()
{
    const qint64 now = nowMs();
    QList<QWebSocket *> dead;
    for (const Link &l : std::as_const(m_links)) {
        if (l.ready)
            write(l.ws, { { "t", "ping" }, { "c", double(now) } });
        // Someone may take a minute to answer the question.
        const bool asking = l.pairing || l.ws == m_request;
        if (now - l.heardAt > (asking ? 60'000 : kLinkMs))
            dead << l.ws;
    }
    for (QWebSocket *ws : dead) {
        const bool open = ws->state() != QAbstractSocket::UnconnectedState;
        ws->abort();
        if (!open) {   // never got through: no disconnected() comes
            m_links.removeIf([ws](const Link &l) { return l.ws == ws; });
            ws->deleteLater();
            emit changed();
        }
    }
}

QStringList LanLink::paired() const
{
    QStringList out;
    for (const auto &p : m_secrets)
        out << p.second;
    out.sort();
    return out;
}

void LanLink::forgetAll()
{
    m_secrets.clear();
    AppPaths::settings()->remove("lan/paired");
    const QList<Link> links = m_links;
    for (const Link &l : links)
        l.ws->close();
    emit changed();
}

// ---- for OnlineService ----------------------------------------------------------------

void LanLink::setAccount(const QString &deviceId, const QHash<QString, QString> &keys)
{
    if (deviceId == m_device && keys == m_accountKeys)
        return;
    const bool renamed = deviceId != m_device;
    m_device = deviceId;
    m_accountKeys = keys;
    if (renamed && m_beaconTimer.isActive())
        beacon();
    emit changed();
}

QList<LanLink::Peer> LanLink::linked() const
{
    QList<Peer> out;
    for (const Link &l : m_links)
        if (l.ready)
            out << Peer { l.id, l.name, l.device };
    return out;
}

bool LanLink::isLinked(const QString &id) const
{
    return std::any_of(m_links.cbegin(), m_links.cend(), [&id](const Link &l) { return l.ready && l.id == id; });
}

void LanLink::send(const QString &id, const QJsonObject &message)
{
    if (const Link *l = ready(id))
        write(l->ws, { { "t", "msg" }, { "m", message } });
}
