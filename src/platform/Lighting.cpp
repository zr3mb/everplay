#include "Lighting.h"

#include "AppPaths.h"
#include "PlayerController.h"

#include <QCoreApplication>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QSettings>
#include <QtEndian>

#include <algorithm>

namespace {

constexpr quint16 kOpenRgbPort = 6742;
constexpr double kTau = 6.283185307179586;
// OpenRGB SDK packets (protocol version 0: this client never asks for a newer one).
enum : quint32 {
    RequestControllerCount = 0,
    RequestControllerData = 1,
    SetClientName = 50,
    DeviceListUpdated = 100,
    UpdateLeds = 1050,
    SetCustomMode = 1100,
};

// The effects, in the order the settings list them.
const QStringList kModes {
    QStringLiteral("auto"), QStringLiteral("pulse"), QStringLiteral("strobe"), QStringLiteral("blinder"),
    QStringLiteral("chase"), QStringLiteral("wave"), QStringLiteral("laser"), QStringLiteral("spin"),
    QStringLiteral("ripple"), QStringLiteral("split"), QStringLiteral("fire"), QStringLiteral("rain"),
    QStringLiteral("uv"), QStringLiteral("sparkle"), QStringLiteral("meter"), QStringLiteral("rave"),
    QStringLiteral("spectrum"), QStringLiteral("cover"),
};
// What "auto" goes through, a new one every 16 beats and on every drop.
const QStringList kAutoEffects {
    QStringLiteral("pulse"), QStringLiteral("chase"), QStringLiteral("laser"), QStringLiteral("wave"),
    QStringLiteral("spin"), QStringLiteral("split"), QStringLiteral("fire"), QStringLiteral("ripple"),
    QStringLiteral("rain"), QStringLiteral("uv"), QStringLiteral("sparkle"), QStringLiteral("blinder"),
    QStringLiteral("rave"),
};
// These light each LED by its place; the others give a device one colour.
const QStringList kPerLed {
    QStringLiteral("spin"), QStringLiteral("laser"), QStringLiteral("ripple"), QStringLiteral("meter"),
    QStringLiteral("sparkle"), QStringLiteral("chase"), QStringLiteral("wave"), QStringLiteral("fire"),
    QStringLiteral("split"), QStringLiteral("rain"), QStringLiteral("uv"),
};

// Razer devices and how their LEDs are laid out: rows × columns (a single row for strips and rings).
struct ChromaDevice { const char *name; const char *effect; int rows; int cols; };
const ChromaDevice kChromaDevices[] = {
    { "keyboard", "CHROMA_CUSTOM", 6, 22 }, { "mouse", "CHROMA_CUSTOM2", 9, 7 }, { "mousepad", "CHROMA_CUSTOM", 1, 15 },
    { "headset", "CHROMA_CUSTOM", 1, 5 },  { "keypad", "CHROMA_CUSTOM", 4, 5 },  { "chromalink", "CHROMA_CUSTOM", 1, 5 },
};

// A point on a ring, for LEDs whose place on the device isn't known (strips, fans, a pump's ring).
QPointF onRing(int i, int n)
{
    if (n <= 1)
        return { 0.5, 0.5 };
    const double a = kTau * i / n;
    return { 0.5 + 0.45 * std::cos(a), 0.5 + 0.45 * std::sin(a) };
}

// The same random number for the same inputs, 0..1.
double noise(double a, double b)
{
    const double s = std::sin(a * 12.9898 + b * 78.233) * 43758.5453;
    return s - std::floor(s);
}

int bgr(const QColor &c) { return c.blue() << 16 | c.green() << 8 | c.red(); }
quint32 packRgb(const QColor &c) { return quint32(c.red()) | quint32(c.green()) << 8 | quint32(c.blue()) << 16; }

QByteArray packet(quint32 device, quint32 id, const QByteArray &payload)
{
    QByteArray header("ORGB", 4);
    header.resize(16);
    qToLittleEndian<quint32>(device, header.data() + 4);
    qToLittleEndian<quint32>(id, header.data() + 8);
    qToLittleEndian<quint32>(quint32(payload.size()), header.data() + 12);
    return header + payload;
}

double average(const QList<qreal> &bands, int from, int to)
{
    double sum = 0;
    int n = 0;
    for (int i = from; i < to && i < bands.size(); ++i, ++n)
        sum += bands.at(i);
    return n ? sum / n : 0.0;
}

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

// A controller's LEDs from its description (protocol version 0): how many, and where each sits — by the key
// map of a keyboard's zone, round a ring for the others. -1 when it can't be read.
int describe(const QByteArray &data, QString *name, QList<QPointF> *points)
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
    points->clear();
    const quint16 zones = r.num<quint16>();
    for (int z = 0; z < zones && r.ok; ++z) {
        r.str();
        r.skip(4 * 3);                 // type, LEDs min / max
        const int count = int(r.num<quint32>());
        const quint16 matrix = r.num<quint16>();   // the key map's size in bytes: height, width, map
        const qsizetype start = points->size();
        for (int i = 0; i < count; ++i)
            points->append(onRing(i, count));
        if (matrix >= 8 && r.ok) {
            const quint32 height = r.num<quint32>(), width = r.num<quint32>();
            const qsizetype cells = (matrix - 8) / 4;
            for (qsizetype c = 0; c < cells && r.ok; ++c) {
                const quint32 led = r.num<quint32>();   // the LED of this key in the zone, 0xFFFFFFFF = none
                if (width > 0 && height > 0 && led < quint32(count))
                    (*points)[start + led] = QPointF((c % width + 0.5) / width, (c / width + 0.5) / height);
            }
        } else {
            r.skip(matrix);
        }
    }
    const quint16 leds = r.num<quint16>();
    for (int l = 0; l < leds && r.ok; ++l) {
        r.str();
        r.skip(4);
    }
    const quint16 colors = r.num<quint16>();
    if (r.ok && r.at + 4 * qsizetype(colors) == qsizetype(size)) {
        while (points->size() < colors)
            points->append(onRing(int(points->size()), colors));
        points->resize(colors);
        return colors;
    }
    // Not the layout expected: the colours still end it, as [count][count × 4 bytes]; the LEDs go round a ring.
    for (qsizetype n = (data.size() - 6) / 4; n > 0; --n) {
        const qsizetype at = data.size() - 2 - 4 * n;
        if (at >= 4 && qFromLittleEndian<quint16>(data.constData() + at) == n) {
            points->clear();
            for (int i = 0; i < n; ++i)
                points->append(onRing(i, int(n)));
            return int(n);
        }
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
    if (!kModes.contains(m_mode))
        m_mode = QStringLiteral("auto");
    m_brightness = std::clamp(s->value("lighting/brightness", 1.0).toDouble(), 0.05, 1.0);
    m_strobe = s->value("lighting/strobe", false).toBool();
    m_timing = std::clamp(s->value("lighting/timing", 0).toInt(), -200, 300);
    m_openRgb = s->value("lighting/openRgb", true).toBool();
    m_host = s->value("lighting/openRgbHost", m_host).toString();
    m_chroma = s->value("lighting/chroma", true).toBool();
    m_effect = m_mode;

    m_timer.setInterval(16);   // 60 frames a second: a kick shows within a frame
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &Lighting::tick);

    m_retry.setSingleShot(true);
    m_retry.setInterval(5000);
    connect(&m_retry, &QTimer::timeout, this, &Lighting::openRgbConnect);
    connect(&m_socket, &QTcpSocket::connected, this, [this] {
        // Small packets go out at once rather than being gathered (Nagle), which held frames back.
        m_socket.setSocketOption(QAbstractSocket::LowDelayOption, 1);
        openRgbSend(0, SetClientName, QByteArray("Everplay", 9));   // with its closing zero
        openRgbSend(0, RequestControllerCount);
    });
    connect(&m_socket, &QTcpSocket::readyRead, this, &Lighting::openRgbRead);
    connect(&m_socket, &QTcpSocket::stateChanged, this, [this](QAbstractSocket::SocketState state) {
        if (state == QAbstractSocket::UnconnectedState) {
            m_controllers.clear();
            m_buffer.clear();
            m_pending = -1;
            m_openRgbReady = false;
            m_sentOpenRgb.clear();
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

QStringList Lighting::modes() const
{
    return kModes;
}

void Lighting::setMode(const QString &mode)
{
    if (mode == m_mode || !kModes.contains(mode))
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

void Lighting::setStrobe(bool on)
{
    if (on == m_strobe)
        return;
    m_strobe = on;
    AppPaths::settings()->setValue("lighting/strobe", on);
    emit settingsChanged();
}

void Lighting::setTiming(int ms)
{
    ms = std::clamp(ms, -200, 300);
    if (ms == m_timing)
        return;
    m_timing = ms;
    AppPaths::settings()->setValue("lighting/timing", ms);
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
        m_frames.clear();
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

// ---- following the music ------------------------------------------------------------------

void Lighting::tick()
{
    const double dt = std::min(0.1, m_clock.restart() / 1000.0);
    analyse(dt);
    const QColor c = uniform();
    if (c != m_color) {
        m_color = c;
        emit colorChanged();
    }
    if (!m_enabled)
        return;
    // Drawn now from the samples the sound card has just taken, sent when it lets them out: the lights meet
    // the sound rather than coming ahead of it.
    Frame f;
    f.due = m_t + delay();
    if (m_openRgb && m_openRgbReady)
        f.openRgb = openRgbFrame();
    if (m_chroma && !m_chromaUri.isEmpty())
        f.chroma = chromaFrame();
    m_frames.append(f);
    if (m_frames.size() > 60)
        m_frames.removeFirst();
    flush();
}

void Lighting::flush()
{
    // The newest frame that is due; older ones are dropped, so a slow device never falls behind.
    qsizetype ready = -1;
    for (qsizetype i = 0; i < m_frames.size(); ++i)
        if (m_frames.at(i).due <= m_t)
            ready = i;
    if (ready < 0)
        return;
    const Frame f = m_frames.at(ready);
    m_frames.remove(0, ready + 1);
    // OpenRGB: only onto an empty line, so what goes is never older than one frame.
    if (!f.openRgb.isEmpty() && f.openRgb != m_sentOpenRgb && m_socket.state() == QAbstractSocket::ConnectedState
        && m_socket.bytesToWrite() == 0) {
        m_socket.write(f.openRgb);
        m_sentOpenRgb = f.openRgb;
    }
    // Chroma: one request at a time per device.
    for (int d = 0; d < kChromaCount; ++d)
        if (!f.chroma[d].isEmpty() && f.chroma[d] != m_chromaSent[d] && !m_chromaBusy[d])
            chromaSend(d, f.chroma[d]);
}

double Lighting::delay() const
{
    return m_player ? std::clamp(m_player->outputLatency() + m_timing / 1000.0, 0.0, 0.5) : 0.0;
}

double Lighting::phase() const
{
    return std::clamp((m_t - m_beatAt) / m_period, 0.0, 1.0);
}

void Lighting::analyse(double dt)
{
    m_t += dt;
    m_bands = m_player->spectrum();
    const QList<qreal> raw = m_player->rawSpectrum();
    const double rawBass = average(raw, 0, 6);
    m_bass = average(m_bands, 0, 6);
    const double mid = average(m_bands, 6, 20);
    m_high = average(m_bands, 20, 48);
    m_playing = m_player->playing();
    m_level = std::clamp(m_player->level() * 1.6, 0.0, 1.0);

    // A beat: the bass level (linear: the bars clip in loud, distorted music) rising fast against its own recent
    // past, and strongly against the recent strongest rises, at least half a beat after the last one. The tempo is
    // the median of the last gaps.
    const double env = m_player->bassEnvelope();
    m_envPeak = std::max({ env, m_envPeak * (1 - dt / 4.0), 0.01 });
    const double bassNow = env / m_envPeak;
    const double rise = bassNow - m_envLag;
    m_envLag += (bassNow - m_envLag) * std::min(1.0, dt / 0.09);
    m_riseMax = std::max(rise, m_riseMax * (1 - dt / 2.5));
    const double gap = std::clamp(m_period * 0.55, 0.15, 0.3);
    const bool found = m_playing && rise > std::max(0.10, 0.55 * m_riseMax) && bassNow > 0.3 && m_t - m_beatAt > gap;
    // Loud music in which no kick is found (a wall of distorted bass): the beats go on at the tempo, so the show
    // never stands still. shortcut: at most 64 of them in a row (about 25 s), and only on a tempo already known.
    const double since = m_t - m_beatAt;
    const bool carried = !found && m_playing && m_tempoKnown && m_level > 0.3 && m_synthetic < 64
                         && since > m_period * 1.15 && since < m_period * 2.5;
    if (found || carried) {
        if (found) {
            const double interval = m_t - m_beatAt;
            if (interval > 0.25 && interval < 1.2) {
                std::rotate(m_intervals.begin(), m_intervals.begin() + 1, m_intervals.end());
                m_intervals.back() = interval;
                QList<double> known;
                for (const double v : m_intervals)
                    if (v > 0)
                        known << v;
                if (known.size() >= 3) {
                    std::sort(known.begin(), known.end());
                    m_period = known.at(known.size() / 2);
                    m_tempoKnown = true;
                }
            }
            m_beatAt = m_t;
            m_synthetic = 0;
        } else {
            m_beatAt += m_period;
            ++m_synthetic;
        }
        m_flash = 1.0;
        m_kick = 1.0;
        ++m_beats;
        m_beatTimes[size_t(m_beats) % m_beatTimes.size()] = m_t;
        m_hue = std::fmod(m_hue + 0.13 + QRandomGenerator::global()->bounded(0.2), 1.0);
        // A drop: a hard kick after a build-up, or after a stretch with little bass.
        const bool drop = found && rawBass > 0.5 && (m_slowBass < 0.2 || m_build > 0.5);
        if (drop) {
            m_dropAt = m_t;
            m_dropUntil = m_t + 1.5;
            m_build = 0;
        }
        if (m_mode == QLatin1String("auto") && (drop || m_beats % 16 == 0))
            m_autoIndex = (m_autoIndex + 1) % int(kAutoEffects.size());
    }
    m_slowBass += (m_bass - m_slowBass) * std::min(1.0, dt / 3.0);
    // A build-up: the bass gone, the rest still going (a snare roll, a riser, a breakdown before the drop).
    if (m_playing && m_slowBass < 0.18 && m_level > 0.2 && mid + m_high > 0.15)
        m_build = std::min(1.0, m_build + dt * 0.22);   // fully up in about four and a half seconds
    else
        m_build = std::max(0.0, m_build - dt * (m_bass > 0.4 ? 2.0 : 0.5));
    m_flash = std::max(0.0, m_flash - dt * 3.0);   // gone in a third of a second
    m_kick = std::max(0.0, m_kick - dt / 0.11);    // gone in a tenth of a second: black between the kicks
    m_spin = std::fmod(m_spin + dt * (0.12 + m_bass * 1.2), 1.0);
    m_scan += dt * (1.2 + m_bass * 4.0);
    m_effect = m_mode == QLatin1String("auto") ? kAutoEffects.at(m_autoIndex) : m_mode;
}

bool Lighting::perLed() const
{
    return kPerLed.contains(m_effect);
}

QColor Lighting::finish(double h, double s, double v) const
{
    const bool calm = m_effect == QLatin1String("cover") || m_effect == QLatin1String("spectrum")
                      || m_effect == QLatin1String("meter");
    if (m_playing && !calm) {
        if (m_build > 0.35) {
            // A build-up: flashes coming faster and faster, the colour going white; black in the gap before the drop.
            const double rate = 2 + 14 * m_build * m_build;
            const bool on = std::fmod(m_t * rate, 1.0) < 0.5;
            s *= 1 - 0.8 * m_build;
            v = m_strobe ? (on ? 1.0 : v * 0.2) : std::max(v, (on ? 0.35 : 0.2) + 0.5 * m_build);
            if (m_level < 0.06)
                v = 0;
        }
        if (dropping()) {
            const double age = m_t - m_dropAt;
            if (m_strobe && int(m_t * 12) % 2 == 0) {
                s = 0;   // the drop: twelve white flashes a second
                v = 1;
            } else if (!m_strobe && age < 0.6) {
                s *= age / 0.6;   // the drop without strobe: a white blast fading back into colour
                v = std::max(v, 1 - age / 0.6 * 0.5);
            }
        }
    }
    h -= std::floor(h);
    return QColor::fromHsvF(float(h), float(std::clamp(s, 0.0, 1.0)), float(std::clamp(v * m_brightness, 0.0, 1.0)));
}

QColor Lighting::uniform() const
{
    if (!m_playing) {
        // Nothing plays: the cover's colour, dimmed.
        const QColor a = m_player->colorA();
        return QColor::fromHsvF(std::max(0.0f, a.hsvHueF()), a.hsvSaturationF(), float(0.25 * m_brightness));
    }
    double h = m_hue, s = 1, v = 0;
    if (m_effect == QLatin1String("strobe")) {
        if (m_strobe) {
            s = m_beats % 2 ? 0 : 1;   // white and colour by turns, black between the beats
            v = m_flash > 0.6 ? 1 : 0;
        } else {
            v = 0.08 + 0.92 * m_flash;   // without strobe: a flash that fades, never a hard cut
        }
    } else if (m_effect == QLatin1String("pulse")) {
        v = m_kick;   // a new colour on every kick, black between
    } else if (m_effect == QLatin1String("blinder")) {
        if (m_beats % 4 == 0 && m_flash > 0.05) {
            h = 0.09;   // the one of every bar: the blinders, warm white
            s = 0.3;
            v = m_flash;
        } else {
            v = 0.15 + 0.3 * m_level + 0.3 * m_kick;
        }
    } else if (m_effect == QLatin1String("spectrum")) {
        // The colour wheel turns slowly; where the sound sits (bass, middle, highs) moves along it.
        const double mid = average(m_bands, 6, 20);
        const double total = m_bass + mid + m_high + 1e-6;
        h = m_spin + (mid * 0.25 + m_high * 0.5) / total;
        v = 0.15 + 0.85 * std::max(m_level, m_flash * 0.8);
    } else if (m_effect == QLatin1String("cover")) {
        // The cover's colours: the first one breathing with the loudness, the second on the beat.
        const QColor a = m_player->colorA(), b = m_player->colorB();
        const double f = m_flash * 0.7;
        const QColor mixed = QColor::fromRgbF(a.redF() * (1 - f) + b.redF() * f, a.greenF() * (1 - f) + b.greenF() * f,
                                              a.blueF() * (1 - f) + b.blueF() * f);
        h = std::max(0.0, double(mixed.hsvHueF()));
        s = std::max(0.6, double(mixed.hsvSaturationF()));
        v = 0.25 + 0.75 * std::max(m_level, m_flash);
    } else {
        // rave, and the one colour of the per-LED effects (the TV, single LEDs)
        v = 0.12 + 0.88 * std::max(m_flash, perLed() ? m_level * 0.7 : 0.0);
    }
    return finish(h, s, v);
}

QColor Lighting::shade(double x, double y) const
{
    if (!perLed() || !m_playing)
        return m_color;
    const double cx = x - 0.5, cy = y - 0.5;
    const double angle = std::atan2(cy, cx) / kTau + 0.5;   // round the device, 0..1
    double h = m_hue, s = 1, v = 0.04;
    const QString &e = m_effect;
    if (e == QLatin1String("spin")) {
        // A colour wheel turning round the device, three bright spokes sweeping with it.
        h = angle + m_spin;
        const double spoke = 0.5 + 0.5 * std::cos((angle - m_spin * 2) * kTau * 3);
        v = 0.12 + 0.88 * std::max(m_flash * 0.6, std::pow(spoke, 4) * (0.4 + 0.6 * m_level));
    } else if (e == QLatin1String("laser")) {
        // Two beams sweeping across, crossing in the middle, in colours a half turn apart.
        const double bx = 0.5 + 0.48 * std::sin(m_scan);
        const double d1 = std::abs(x - bx), d2 = std::abs(x - (1 - bx));
        const double beam = std::max(std::exp(-std::pow(d1 / 0.07, 2)), std::exp(-std::pow(d2 / 0.07, 2)));
        h = d1 < d2 ? m_hue : m_hue + 0.5;
        v = 0.03 + 0.97 * beam * (0.5 + 0.5 * std::max(m_level, m_flash));
    } else if (e == QLatin1String("ripple")) {
        // A ring flying out of the middle on every beat.
        const double d = std::hypot(cx, cy) / 0.7;
        for (const double at : m_beatTimes) {
            const double age = m_t - at;
            if (age < 0 || age > 1.2)
                continue;
            const double ring = std::exp(-std::pow((d - age * 1.1) / 0.09, 2)) * (1 - age / 1.2);
            if (ring > v) {
                v = ring;
                h = m_hue + age * 0.35;
            }
        }
    } else if (e == QLatin1String("meter") && !m_bands.isEmpty()) {
        // The spectrum across the device, each column a band, green at the bottom to red at the top.
        const int band = std::clamp(int(x * m_bands.size()), 0, int(m_bands.size()) - 1);
        const double height = 1 - y;
        if (height <= std::min(1.0, m_bands.at(band) * 1.4)) {
            h = 0.33 * (1 - height);
            v = 1;
        } else {
            h = 0.66;
            v = 0.05;
        }
    } else if (e == QLatin1String("sparkle")) {
        // Keys lighting up at random in random colours, more of them the louder it is, new ones every beat.
        const double cell = noise(std::round(x * 40), std::round(y * 40));
        if (noise(cell * 97, m_beats) < 0.12 + 0.5 * m_level) {
            h = noise(cell, m_beats * 3.1);
            v = std::max(m_flash, 0.35 * m_level);
        } else {
            v = 0.05;
        }
    } else if (e == QLatin1String("chase")) {
        // Lit segments stepping round the device every quarter of a beat, in two colours: a fixture chase.
        const int step = m_beats * 4 + int(phase() * 4);
        const int segment = int(angle * 8);
        if ((segment + step) % 4 == 0) {
            h = segment % 2 ? m_hue : m_hue + 0.5;
            v = 1;
        } else {
            v = 0.03;
        }
    } else if (e == QLatin1String("wave")) {
        // A band of colour running across, one pass every two beats, its colour shifting along the way.
        const double pos = std::fmod((m_t - m_beatAt) / (m_period * 2) + (m_beats % 2) * 0.5, 1.0);
        double d = std::abs(x - pos);
        d = std::min(d, 1 - d);
        v = 0.06 + 0.94 * std::exp(-std::pow(d / 0.14, 2)) * (0.6 + 0.4 * std::max(m_level, m_kick));
        h = m_hue + x * 0.25;
    } else if (e == QLatin1String("fire")) {
        // Pyro: flames rising from the bottom and flaring on every kick, red at the tips, yellow at the root.
        const double height = 1 - y;
        const double n = noise(std::floor(x * 18), std::floor(m_t * 14));
        const double top = 0.2 + 0.45 * m_level + 0.45 * m_kick * (0.5 + 0.5 * n);
        if (height < top) {
            const double k = height / top;
            h = 0.12 * (1 - k);
            v = 1 - 0.55 * k;
        } else {
            h = 0.02;
            v = 0.03;
        }
    } else if (e == QLatin1String("split")) {
        // The two halves flashing by turns on the beat, in colours a half turn apart.
        const bool left = x < 0.5;
        h = left ? m_hue : m_hue + 0.5;
        v = left == (m_beats % 2 == 0) ? 0.15 + 0.85 * m_flash : 0.04;
    } else if (e == QLatin1String("rain")) {
        // Drops of light falling down the columns, faster with the highs.
        const double column = std::floor(x * 22);
        const double head = std::fmod(noise(column, 7.0) + m_t * (0.5 + m_high * 3), 1.2) - 0.1;
        const double tail = head - y;
        if (tail >= 0 && tail < 0.35) {
            v = 1 - tail / 0.35;
            h = m_hue + noise(column, 3.0) * 0.15;
            s = tail < 0.05 ? 0.3 : 1;
        } else {
            v = 0.03;
        }
    } else if (e == QLatin1String("uv")) {
        // Black light: deep violet breathing with the kick, white specks on the highs.
        const double cell = noise(std::round(x * 40), std::round(y * 40));
        if (noise(cell * 31, std::floor(m_t * 20)) < 0.03 + m_high * 0.35) {
            s = 0;
            v = 1;
        } else {
            h = 0.76;
            v = 0.2 + 0.35 * m_kick + 0.2 * m_level;
        }
    }
    return finish(h, s, v);
}

// ---- OpenRGB --------------------------------------------------------------------------------

void Lighting::openRgbConnect()
{
    if (!m_enabled || !m_openRgb || m_socket.state() != QAbstractSocket::UnconnectedState)
        return;
    m_socket.connectToHost(m_host, kOpenRgbPort);
}

void Lighting::openRgbSend(quint32 device, quint32 id, const QByteArray &payload)
{
    m_socket.write(packet(device, id, payload));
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
        const quint32 id = qFromLittleEndian<quint32>(m_buffer.constData() + 8);
        const quint32 size = qFromLittleEndian<quint32>(m_buffer.constData() + 12);
        if (m_buffer.size() < 16 + qsizetype(size))
            return;
        const QByteArray data = m_buffer.mid(16, size);
        m_buffer.remove(0, 16 + qsizetype(size));
        openRgbPacket(device, id, data);
    }
}

void Lighting::openRgbPacket(quint32 device, quint32 id, const QByteArray &data)
{
    if (id == RequestControllerCount && data.size() >= 4) {
        const quint32 count = qFromLittleEndian<quint32>(data.constData());
        m_controllers.clear();
        m_openRgbReady = count == 0;
        m_pending = int(count);
        for (quint32 i = 0; i < count; ++i)
            openRgbSend(i, RequestControllerData);
        emit statusChanged();
    } else if (id == RequestControllerData && m_pending > 0) {
        Controller c;
        c.index = device;
        const int leds = describe(data, &c.name, &c.points);
        if (leds > 0) {
            c.leds = quint16(leds);
            m_controllers.append(c);
        }
        if (--m_pending == 0) {
            // Each device in its own direct mode, so the colours sent take effect.
            for (const Controller &ctl : std::as_const(m_controllers))
                openRgbSend(ctl.index, SetCustomMode);
            m_openRgbReady = true;
            m_sentOpenRgb.clear();
            emit statusChanged();
        }
    } else if (id == DeviceListUpdated) {
        openRgbSend(0, RequestControllerCount);   // a device came or went
    }
}

QByteArray Lighting::openRgbFrame() const
{
    QByteArray out;
    const bool each = perLed();
    const quint32 one = packRgb(m_color);
    for (const Controller &ctl : m_controllers) {
        QByteArray p(6 + 4 * qsizetype(ctl.leds), Qt::Uninitialized);
        qToLittleEndian<quint32>(quint32(p.size()), p.data());
        qToLittleEndian<quint16>(ctl.leds, p.data() + 4);
        for (int i = 0; i < ctl.leds; ++i) {
            const QPointF at = i < ctl.points.size() ? ctl.points.at(i) : QPointF(0.5, 0.5);
            qToLittleEndian<quint32>(each ? packRgb(shade(at.x(), at.y())) : one, p.data() + 6 + 4 * i);
        }
        out += packet(ctl.index, UpdateLeds, p);
    }
    return out;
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
    for (const ChromaDevice &d : kChromaDevices)
        devices.append(QString::fromLatin1(d.name));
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
        m_chromaBusy.fill(false);
        for (QByteArray &sent : m_chromaSent)
            sent.clear();
        m_chromaBeat.start();
        emit statusChanged();
    });
}

std::array<QByteArray, Lighting::kChromaCount> Lighting::chromaFrame() const
{
    std::array<QByteArray, kChromaCount> out;
    const bool each = perLed();
    for (int i = 0; i < kChromaCount; ++i) {
        const ChromaDevice &d = kChromaDevices[i];
        QJsonObject effect;
        if (!each) {
            effect = { { "effect", "CHROMA_STATIC" }, { "param", QJsonObject { { "color", bgr(m_color) } } } };
        } else {
            // Each key / zone by its place: a grid of rows, or a strip going round like a ring.
            QJsonArray rows;
            for (int r = 0; r < d.rows; ++r) {
                QJsonArray row;
                for (int c = 0; c < d.cols; ++c) {
                    const QPointF at = d.rows == 1 ? onRing(c, d.cols) : QPointF((c + 0.5) / d.cols, (r + 0.5) / d.rows);
                    row.append(bgr(shade(at.x(), at.y())));
                }
                rows.append(row);
            }
            effect = { { "effect", QString::fromLatin1(d.effect) }, { "param", d.rows == 1 ? rows.first() : QJsonValue(rows) } };
        }
        out[size_t(i)] = QJsonDocument(effect).toJson(QJsonDocument::Compact);
    }
    return out;
}

void Lighting::chromaSend(int device, const QByteArray &body)
{
    m_chromaBusy[size_t(device)] = true;
    m_chromaSent[size_t(device)] = body;
    QNetworkRequest req(QUrl(m_chromaUri + QLatin1Char('/') + QLatin1String(kChromaDevices[device].name)));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_net.put(req, body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, device] {
        reply->deleteLater();
        m_chromaBusy[size_t(device)] = false;
    });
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
