#include "Lighting.h"

#include "AppPaths.h"
#include "PlayerController.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QSettings>
#include <QtEndian>

#include <algorithm>
#include <cmath>

namespace {

constexpr quint16 kOpenRgbPort = 6742;
// OpenRGB SDK packets (protocol version 0: this client never asks for a newer one).
enum : quint32 {
    RequestControllerCount = 0,
    RequestControllerData = 1,
    SetClientName = 50,
    DeviceListUpdated = 100,
    UpdateLeds = 1050,
    SetCustomMode = 1100,
};

const char *const kChromaDevices[] = { "keyboard", "mouse", "mousepad", "headset", "keypad", "chromalink" };

// Reads OpenRGB's little-endian fields; `ok` turns false past the end.
struct Reader
{
    const QByteArray &d;
    qsizetype at = 0;
    bool ok = true;

    template<typename T> T num()
    {
        if (!ok || at + qsizetype(sizeof(T)) > d.size()) {
            ok = false;
            return T();
        }
        const T v = qFromLittleEndian<T>(d.constData() + at);
        at += qsizetype(sizeof(T));
        return v;
    }
    QString str()   // a 16-bit length (with the closing zero), then the bytes
    {
        const quint16 len = num<quint16>();
        if (!ok || at + len > d.size()) {
            ok = false;
            return {};
        }
        const QString s = QString::fromUtf8(d.constData() + at, std::max(0, int(len) - 1));
        at += len;
        return s;
    }
    void skip(qsizetype n)
    {
        if (n < 0 || at + n > d.size())
            ok = false;
        else
            at += n;
    }
};

// How many LEDs a controller has, from its description (protocol version 0), or -1.
int ledCount(const QByteArray &data, QString *name)
{
    Reader r { data };
    const quint32 size = r.num<quint32>();
    r.num<qint32>();                   // type
    *name = r.str();
    for (int i = 0; i < 4; ++i)
        r.str();                       // description, version, serial, location
    const quint16 modes = r.num<quint16>();
    r.num<qint32>();                   // the active mode
    for (int m = 0; m < modes && r.ok; ++m) {
        r.str();
        r.skip(4 * 9);                 // value, flags, speed min / max, colours min / max, speed, direction, colour mode
        r.skip(4 * qsizetype(r.num<quint16>()));
    }
    const quint16 zones = r.num<quint16>();
    for (int z = 0; z < zones && r.ok; ++z) {
        r.str();
        r.skip(4 * 4);                 // type, LEDs min / max / count
        r.skip(r.num<quint16>());      // the matrix: its size in bytes, then height, width and map
    }
    const quint16 leds = r.num<quint16>();
    for (int l = 0; l < leds && r.ok; ++l) {
        r.str();
        r.skip(4);
    }
    const quint16 colors = r.num<quint16>();
    if (r.ok && r.at + 4 * qsizetype(colors) == qsizetype(size))
        return colors;
    // Not the layout expected: the colours still end it, as [count][count × 4 bytes].
    for (qsizetype n = (data.size() - 6) / 4; n > 0; --n) {
        const qsizetype at = data.size() - 2 - 4 * n;
        if (at >= 4 && qFromLittleEndian<quint16>(data.constData() + at) == n)
            return int(n);
    }
    return -1;
}

} // namespace

Lighting *Lighting::instance()
{
    static Lighting *inst = new Lighting;
    return inst;
}

Lighting *Lighting::create(QQmlEngine *, QJSEngine *)
{
    Lighting *l = instance();
    QJSEngine::setObjectOwnership(l, QJSEngine::CppOwnership);
    return l;
}

Lighting::Lighting(QObject *parent)
    : QObject(parent)
{
    QSettings *s = AppPaths::settings();
    m_enabled = s->value("lighting/enabled", false).toBool();
    m_mode = s->value("lighting/mode", m_mode).toString();
    m_brightness = std::clamp(s->value("lighting/brightness", 1.0).toDouble(), 0.05, 1.0);
    m_openRgb = s->value("lighting/openRgb", true).toBool();
    m_host = s->value("lighting/openRgbHost", m_host).toString();
    m_chroma = s->value("lighting/chroma", true).toBool();

    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &Lighting::tick);

    m_retry.setSingleShot(true);
    m_retry.setInterval(5000);
    connect(&m_retry, &QTimer::timeout, this, &Lighting::openRgbConnect);
    connect(&m_socket, &QTcpSocket::connected, this, [this] {
        openRgbSend(0, SetClientName, QByteArray("Everplay", 9));   // with its closing zero
        openRgbSend(0, RequestControllerCount);
    });
    connect(&m_socket, &QTcpSocket::readyRead, this, &Lighting::openRgbRead);
    connect(&m_socket, &QTcpSocket::errorOccurred, this, [this] { m_openRgbError = m_socket.errorString(); });
    connect(&m_socket, &QTcpSocket::stateChanged, this, [this](QAbstractSocket::SocketState state) {
        if (state == QAbstractSocket::UnconnectedState) {
            m_controllers.clear();
            m_buffer.clear();
            m_pending = -1;
            m_openRgbReady = false;
            if (m_enabled && m_openRgb)
                m_retry.start();   // OpenRGB started later, or restarted
        }
        emit statusChanged();
    });

    m_chromaBeat.setInterval(5000);
    connect(&m_chromaBeat, &QTimer::timeout, this, [this] {
        if (m_chromaUri.isEmpty())
            return;
        QNetworkReply *reply = m_net.put(QNetworkRequest(QUrl(m_chromaUri + QStringLiteral("/heartbeat"))), QByteArray());
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            if (reply->error() == QNetworkReply::NoError)
                return;
            // Synapse restarted or ended the session: a new one.
            m_chromaUri.clear();
            m_chromaBeat.stop();
            emit statusChanged();
            if (m_enabled && m_chroma)
                chromaConnect();
        });
    });
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &Lighting::chromaClose);
}

void Lighting::attach(PlayerController *player)
{
    m_player = player;
    updateRunning();
}

// ---- settings -------------------------------------------------------------------------

void Lighting::setEnabled(bool on)
{
    if (on == m_enabled)
        return;
    m_enabled = on;
    AppPaths::settings()->setValue("lighting/enabled", on);
    emit settingsChanged();
    updateRunning();
}

void Lighting::setMode(const QString &mode)
{
    if (mode == m_mode || (mode != QLatin1String("cover") && mode != QLatin1String("spectrum") && mode != QLatin1String("rave")))
        return;
    m_mode = mode;
    AppPaths::settings()->setValue("lighting/mode", mode);
    emit settingsChanged();
}

void Lighting::setBrightness(double b)
{
    b = std::clamp(b, 0.05, 1.0);
    if (qFuzzyCompare(b, m_brightness))
        return;
    m_brightness = b;
    AppPaths::settings()->setValue("lighting/brightness", b);
    emit settingsChanged();
}

void Lighting::setOpenRgb(bool on)
{
    if (on == m_openRgb)
        return;
    m_openRgb = on;
    AppPaths::settings()->setValue("lighting/openRgb", on);
    emit settingsChanged();
    updateRunning();
}

void Lighting::setOpenRgbHost(const QString &host)
{
    const QString h = host.trimmed().isEmpty() ? QStringLiteral("127.0.0.1") : host.trimmed();
    if (h == m_host)
        return;
    m_host = h;
    AppPaths::settings()->setValue("lighting/openRgbHost", h);
    emit settingsChanged();
    m_socket.abort();   // and connects to the new address
    updateRunning();
}

void Lighting::setChroma(bool on)
{
    if (on == m_chroma)
        return;
    m_chroma = on;
    AppPaths::settings()->setValue("lighting/chroma", on);
    emit settingsChanged();
    updateRunning();
}

bool Lighting::chromaAvailable() const
{
#ifdef Q_OS_WIN
    return true;
#else
    return false;   // Razer devices on Linux: OpenRazer, through OpenRGB
#endif
}

void Lighting::setTvActive(bool on)
{
    if (on == m_tvActive)
        return;
    m_tvActive = on;
    updateRunning();
}

QString Lighting::openRgbStatus() const
{
    if (!m_enabled || !m_openRgb)
        return tr("Off");
    if (m_openRgbReady)
        return tr("Connected — %n devices", "", int(m_controllers.size()));
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        return tr("Connecting…");
    return tr("Not connected — start OpenRGB and turn on its SDK server");
}

QString Lighting::chromaStatus() const
{
    if (!m_enabled || !m_chroma)
        return tr("Off");
    if (!m_chromaUri.isEmpty())
        return tr("Connected");
    if (m_chromaStarting)
        return tr("Connecting…");
    return m_chromaError.isEmpty() ? tr("Not connected") : m_chromaError;
}

void Lighting::updateRunning()
{
    const bool run = m_player && (m_enabled || m_tvActive);
    if (run && !m_timer.isActive()) {
        m_clock.restart();
        m_timer.start();
    } else if (!run) {
        m_timer.stop();
    }
    const bool rgb = m_player && m_enabled;
    if (rgb && m_openRgb) {
        if (m_socket.state() == QAbstractSocket::UnconnectedState && !m_retry.isActive())
            openRgbConnect();
    } else {
        m_retry.stop();
        m_socket.abort();
    }
    if (rgb && m_chroma && chromaAvailable()) {
        if (m_chromaUri.isEmpty() && !m_chromaStarting)
            chromaConnect();
    } else {
        chromaClose();
    }
    emit statusChanged();
}

// ---- the colour --------------------------------------------------------------------------

void Lighting::tick()
{
    const double dt = std::min(0.1, m_clock.restart() / 1000.0);
    const QColor c = compute(dt);
    if (c != m_color) {
        m_color = c;
        emit colorChanged();
    }
    if (!m_enabled)
        return;
    if (m_openRgb && c != m_sentOpenRgb)
        openRgbFrame(c);
    if (m_chroma && c != m_sentChroma)
        chromaFrame(c);
}

QColor Lighting::compute(double dt)
{
    const QList<qreal> s = m_player->spectrum();
    const auto avg = [&s](int from, int to) {
        double sum = 0;
        int n = 0;
        for (int i = from; i < to && i < s.size(); ++i, ++n)
            sum += s.at(i);
        return n ? sum / n : 0.0;
    };
    const double bass = avg(0, 6), mid = avg(6, 20), high = avg(20, 48);
    const bool playing = m_player->playing();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    // A beat: the bass jumps well over its recent average.
    bool beat = false;
    if (playing && bass > m_bassAverage * 1.3 + 0.04 && now - m_lastBeat > 180) {
        m_lastBeat = now;
        m_flash = 1.0;
        beat = true;
    }
    m_bassAverage += (bass - m_bassAverage) * std::min(1.0, dt * 1.5);
    m_flash = std::max(0.0, m_flash - dt * 3.0);   // gone in a third of a second
    const double level = std::clamp(m_player->level() * 1.6, 0.0, 1.0);

    double h = 0, sat = 1, v = 0;
    if (!playing) {
        // Nothing plays: the cover's colour, dimmed.
        const QColor a = m_player->colorA();
        h = std::max(0.0, double(a.hsvHueF()));
        sat = a.hsvSaturationF();
        v = 0.25;
    } else if (m_mode == QLatin1String("rave")) {
        // Another colour on every beat, a flash that fades before the next.
        if (beat)
            m_hue = std::fmod(m_hue + 0.13 + QRandomGenerator::global()->bounded(0.2), 1.0);
        h = m_hue;
        v = 0.12 + 0.88 * m_flash;
    } else if (m_mode == QLatin1String("spectrum")) {
        // The colour wheel turns slowly; where the sound sits (bass, middle, highs) moves along it.
        m_hue = std::fmod(m_hue + dt * 0.03, 1.0);
        const double total = bass + mid + high + 1e-6;
        h = std::fmod(m_hue + (mid * 0.25 + high * 0.5) / total, 1.0);
        v = 0.15 + 0.85 * std::max(level, m_flash * 0.8);
    } else {
        // The cover's colours: the first one breathing with the loudness, the second on the beat.
        const QColor a = m_player->colorA(), b = m_player->colorB();
        const double f = m_flash * 0.7;
        const QColor mixed = QColor::fromRgbF(a.redF() * (1 - f) + b.redF() * f, a.greenF() * (1 - f) + b.greenF() * f,
                                              a.blueF() * (1 - f) + b.blueF() * f);
        h = std::max(0.0, double(mixed.hsvHueF()));
        sat = std::max(0.6, double(mixed.hsvSaturationF()));
        v = 0.25 + 0.75 * std::max(level, m_flash);
    }
    return QColor::fromHsvF(float(h), float(std::clamp(sat, 0.0, 1.0)), float(std::clamp(v * m_brightness, 0.0, 1.0)));
}

// ---- OpenRGB --------------------------------------------------------------------------------

void Lighting::openRgbConnect()
{
    if (!m_enabled || !m_openRgb || m_socket.state() != QAbstractSocket::UnconnectedState)
        return;
    m_openRgbError.clear();
    m_socket.connectToHost(m_host, kOpenRgbPort);
}

void Lighting::openRgbSend(quint32 device, quint32 packet, const QByteArray &payload)
{
    QByteArray header("ORGB", 4);
    header.resize(16);
    qToLittleEndian<quint32>(device, header.data() + 4);
    qToLittleEndian<quint32>(packet, header.data() + 8);
    qToLittleEndian<quint32>(quint32(payload.size()), header.data() + 12);
    m_socket.write(header + payload);
}

void Lighting::openRgbRead()
{
    m_buffer += m_socket.readAll();
    while (m_buffer.size() >= 16) {
        if (!m_buffer.startsWith("ORGB")) {
            m_socket.abort();   // not OpenRGB on that port
            return;
        }
        const quint32 device = qFromLittleEndian<quint32>(m_buffer.constData() + 4);
        const quint32 packet = qFromLittleEndian<quint32>(m_buffer.constData() + 8);
        const quint32 size = qFromLittleEndian<quint32>(m_buffer.constData() + 12);
        if (m_buffer.size() < 16 + qsizetype(size))
            return;
        const QByteArray data = m_buffer.mid(16, size);
        m_buffer.remove(0, 16 + qsizetype(size));
        openRgbPacket(device, packet, data);
    }
}

void Lighting::openRgbPacket(quint32 device, quint32 packet, const QByteArray &data)
{
    if (packet == RequestControllerCount && data.size() >= 4) {
        const quint32 count = qFromLittleEndian<quint32>(data.constData());
        m_controllers.clear();
        m_openRgbReady = count == 0;
        m_pending = int(count);
        for (quint32 i = 0; i < count; ++i)
            openRgbSend(i, RequestControllerData);
        emit statusChanged();
    } else if (packet == RequestControllerData && m_pending > 0) {
        QString name;
        const int leds = ledCount(data, &name);
        if (leds > 0)
            m_controllers.append({ device, quint16(leds), name });
        if (--m_pending == 0) {
            // Each device in its own direct mode, so the colours sent take effect.
            for (const Controller &c : std::as_const(m_controllers))
                openRgbSend(c.index, SetCustomMode);
            m_openRgbReady = true;
            m_sentOpenRgb = QColor();
            emit statusChanged();
        }
    } else if (packet == DeviceListUpdated) {
        openRgbSend(0, RequestControllerCount);   // a device came or went
    }
}

void Lighting::openRgbFrame(const QColor &c)
{
    if (!m_openRgbReady || m_socket.state() != QAbstractSocket::ConnectedState)
        return;
    if (m_socket.bytesToWrite() > 256 * 1024)
        return;   // OpenRGB is behind: skip a frame rather than pile them up
    const quint32 rgb = quint32(c.red()) | quint32(c.green()) << 8 | quint32(c.blue()) << 16;
    for (const Controller &ctl : std::as_const(m_controllers)) {
        QByteArray p(6 + 4 * qsizetype(ctl.leds), Qt::Uninitialized);
        qToLittleEndian<quint32>(quint32(p.size()), p.data());
        qToLittleEndian<quint16>(ctl.leds, p.data() + 4);
        for (int i = 0; i < ctl.leds; ++i)
            qToLittleEndian<quint32>(rgb, p.data() + 6 + 4 * i);
        openRgbSend(ctl.index, UpdateLeds, p);
    }
    m_sentOpenRgb = c;
}

// ---- Razer Chroma ---------------------------------------------------------------------------

void Lighting::chromaConnect()
{
    m_chromaStarting = true;
    m_chromaError.clear();
    QNetworkRequest req(QUrl(QStringLiteral("http://localhost:54235/razer/chromasdk")));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(5000);
    QJsonArray devices;
    for (const char *d : kChromaDevices)
        devices.append(QString::fromLatin1(d));
    const QJsonObject body { { "title", "Everplay" }, { "description", "Lighting that follows the music" },
                             { "author", QJsonObject { { "name", "Everplay" }, { "contact", "https://everplay.404piwko.wtf" } } },
                             { "device_supported", devices }, { "category", "application" } };
    QNetworkReply *reply = m_net.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_chromaStarting = false;
        const QString uri = QJsonDocument::fromJson(reply->readAll()).object().value("uri").toString();
        if (!m_enabled || !m_chroma) {
            if (!uri.isEmpty()) {   // turned off meanwhile
                QNetworkReply *end = m_net.deleteResource(QNetworkRequest(QUrl(uri)));
                connect(end, &QNetworkReply::finished, end, &QObject::deleteLater);
            }
            return;
        }
        if (reply->error() != QNetworkReply::NoError || uri.isEmpty()) {
            m_chromaError = reply->error() == QNetworkReply::ConnectionRefusedError ? tr("Razer Synapse isn't running")
                                                                                     : reply->errorString();
            emit statusChanged();
            QTimer::singleShot(15000, this, [this] {
                if (m_enabled && m_chroma && m_chromaUri.isEmpty() && !m_chromaStarting)
                    chromaConnect();
            });
            return;
        }
        m_chromaUri = uri;
        m_sentChroma = QColor();
        m_chromaBeat.start();
        emit statusChanged();
    });
}

void Lighting::chromaFrame(const QColor &c)
{
    if (m_chromaUri.isEmpty())
        return;
    if (m_chromaClock.isValid() && m_chromaClock.elapsed() < 66)
        return;   // about 15 a second: as much as its REST server takes
    m_chromaClock.restart();
    const int bgr = c.blue() << 16 | c.green() << 8 | c.red();
    const QByteArray body = QJsonDocument(QJsonObject { { "effect", "CHROMA_STATIC" },
                                                        { "param", QJsonObject { { "color", bgr } } } })
                                .toJson(QJsonDocument::Compact);
    for (const char *device : kChromaDevices) {
        QNetworkRequest req(QUrl(m_chromaUri + QLatin1Char('/') + QLatin1String(device)));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        QNetworkReply *reply = m_net.put(req, body);
        connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    }
    m_sentChroma = c;
}

void Lighting::chromaClose()
{
    m_chromaBeat.stop();
    if (m_chromaUri.isEmpty())
        return;
    // Ending the session gives the lights back to Synapse and its own effects.
    QNetworkReply *reply = m_net.deleteResource(QNetworkRequest(QUrl(m_chromaUri)));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    m_chromaUri.clear();
    emit statusChanged();
}
