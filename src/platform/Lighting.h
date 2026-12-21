#pragma once

#include <QByteArray>
#include <QColor>
#include <QElapsedTimer>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QStringList>
#include <QTcpSocket>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cmath>

class PlayerController;
class QQmlEngine;
class QJSEngine;

// RGB lighting that follows the music like a rave's light show, 60 frames a second, from what plays: the kick
// (and the tempo from the kicks), a build-up (energy rising with the bass gone) and the drop after it, the
// spectrum, the cover's colours. An effect lights a device in one colour or each LED by where it sits on its
// device; "auto" changes the effect every 16 beats and on every drop, and build-ups and drops play over most
// effects. The frames go out as late as the sound card holds the music, so the lights meet what is heard.
// - OpenRGB (openrgb.org) with its SDK server on: AIO coolers, motherboards, RAM, graphics cards, fans,
//   keyboards and mice of most brands. Its network protocol (version 0) on port 6742; a keyboard's key map gives
//   its LEDs their places, other LEDs go round a ring.
// - Razer Chroma (Windows, Razer Synapse running): Razer keyboards (6 × 22 keys), mice (9 × 7), mousepads,
//   headsets, keypads and Chroma Link devices, through the Chroma SDK's REST server on localhost:54235.
// The TV visualizer (TvVisualizer) gets the same beat, tempo, build-up and drops, live.
class Lighting : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY settingsChanged)
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY settingsChanged)
    Q_PROPERTY(QStringList modes READ modes CONSTANT)
    Q_PROPERTY(double brightness READ brightness WRITE setBrightness NOTIFY settingsChanged)
    // Hard flashes: on the beat, faster and faster through a build-up and twelve a second on a drop. Off by default.
    Q_PROPERTY(bool strobe READ strobe WRITE setStrobe NOTIFY settingsChanged)
    // Moves the lights later (+) or earlier (-) against the sound, in ms, on top of the sound card's delay.
    Q_PROPERTY(int timing READ timing WRITE setTiming NOTIFY settingsChanged)
    Q_PROPERTY(bool openRgb READ openRgb WRITE setOpenRgb NOTIFY settingsChanged)
    Q_PROPERTY(QString openRgbHost READ openRgbHost WRITE setOpenRgbHost NOTIFY settingsChanged)
    Q_PROPERTY(bool chroma READ chroma WRITE setChroma NOTIFY settingsChanged)
    Q_PROPERTY(bool chromaAvailable READ chromaAvailable CONSTANT)
    Q_PROPERTY(QString openRgbStatus READ openRgbStatus NOTIFY statusChanged)
    Q_PROPERTY(QString chromaStatus READ chromaStatus NOTIFY statusChanged)
    Q_PROPERTY(QColor color READ color NOTIFY colorChanged)
    Q_PROPERTY(int bpm READ bpm NOTIFY colorChanged)

public:
    static Lighting *instance();
    static Lighting *create(QQmlEngine *, QJSEngine *);

    void attach(PlayerController *player);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QString mode() const { return m_mode; }
    void setMode(const QString &mode);
    QStringList modes() const;
    double brightness() const { return m_brightness; }
    void setBrightness(double b);
    bool strobe() const { return m_strobe; }
    void setStrobe(bool on);
    int timing() const { return m_timing; }
    void setTiming(int ms);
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
    double flash() const { return m_flash; }        // 1 on a beat, fading to 0 in a third of a second
    double kick() const { return m_kick; }          // 1 on a beat, gone in a tenth of a second
    double buildUp() const { return m_build; }      // 0..1 while a build-up rises
    bool dropping() const { return m_t < m_dropUntil; }   // a drop hit in the last moment
    double beatPeriod() const { return m_period; }  // seconds from beat to beat
    int beats() const { return m_beats; }           // beats so far
    double hue() const { return m_hue; }            // the colour of the moment, 0..1, a new one every beat
    double delay() const;                           // seconds until what is analysed now is heard (+ Timing)
    int bpm() const { return int(std::round(60.0 / m_period)); }
    // The TV visualizer is watched: the music is followed even with the RGB devices off.
    void setTvActive(bool on);

signals:
    void settingsChanged();
    void statusChanged();
    void colorChanged();

private:
    explicit Lighting(QObject *parent = nullptr);

    void updateRunning();
    void tick();
    void analyse(double dt);                    // the beat, the tempo, build-ups, drops, the effect in use
    QColor uniform() const;                     // the effect's one colour (and the TV's)
    bool perLed() const;                        // the effect in use lights each LED by its place
    QColor shade(double x, double y) const;     // its colour at (x, y) on a device, each 0..1
    QColor finish(double h, double s, double v) const;   // build-up, drop and brightness over an effect's colour
    double phase() const;                       // where the music is between two beats, 0..1

    // OpenRGB
    struct Controller { quint32 index = 0; quint16 leds = 0; QString name; QList<QPointF> points; };
    void openRgbConnect();
    void openRgbRead();
    void openRgbSend(quint32 device, quint32 packet, const QByteArray &payload = {});
    void openRgbPacket(quint32 device, quint32 packet, const QByteArray &data);
    QByteArray openRgbFrame() const;            // every controller's UPDATELEDS, ready to write

    // Razer Chroma
    static constexpr int kChromaCount = 6;
    void chromaConnect();
    std::array<QByteArray, kChromaCount> chromaFrame() const;   // each device's effect, as JSON
    void chromaSend(int device, const QByteArray &body);
    void chromaClose();

    // The frames wait until the music they show is heard.
    struct Frame { double due = 0; QByteArray openRgb; std::array<QByteArray, kChromaCount> chroma; };
    void flush();

    QPointer<PlayerController> m_player;
    bool m_enabled = false;
    QString m_mode = QStringLiteral("auto");
    double m_brightness = 1.0;
    bool m_strobe = false;
    int m_timing = 0;
    bool m_openRgb = true;
    QString m_host = QStringLiteral("127.0.0.1");
    bool m_chroma = true;
    bool m_tvActive = false;

    QTimer m_timer;
    QElapsedTimer m_clock;
    QColor m_color;
    // what the music does now
    double m_t = 0;                 // seconds the effects have run
    QList<qreal> m_bands;           // smoothed, for what is drawn
    double m_level = 0, m_bass = 0, m_high = 0;
    double m_flash = 0, m_kick = 0;
    double m_envPeak = 0, m_envLag = 0, m_riseMax = 0;   // the bass level against its recent peak and past: beats
    int m_synthetic = 0;            // beats put in on the tempo's grid since the last one found
    bool m_tempoKnown = false;
    double m_slowBass = 0;          // the bass over the last seconds: a drop follows a quiet stretch
    double m_slowHigh = 0;
    double m_build = 0;             // a build-up rising: energy without the bass
    double m_hue = 0;
    double m_spin = 0;
    double m_scan = 0;
    double m_beatAt = -10;          // when the last beat came (m_t)
    double m_period = 0.45;         // seconds between beats (the median of the last ones)
    std::array<double, 8> m_intervals {};
    int m_beats = 0;
    std::array<double, 6> m_beatTimes {};   // the last beats, for the ripples
    double m_dropAt = -10;
    double m_dropUntil = 0;
    int m_autoIndex = 0;
    QString m_effect;               // the effect in use ("auto" picks one)
    bool m_playing = false;

    QList<Frame> m_frames;          // rendered, waiting for their time

    QTcpSocket m_socket;
    QTimer m_retry;
    QByteArray m_buffer;
    QList<Controller> m_controllers;
    int m_pending = -1;            // controllers still being described, -1 = not asked
    bool m_openRgbReady = false;
    QByteArray m_sentOpenRgb;

    QNetworkAccessManager m_net;
    QString m_chromaUri;           // the session's address, empty = no session
    bool m_chromaStarting = false;
    QString m_chromaError;
    QTimer m_chromaBeat;           // the Chroma SDK ends a session left quiet for 15 s
    std::array<bool, kChromaCount> m_chromaBusy {};     // one request at a time per device: the newest frame wins
    std::array<QByteArray, kChromaCount> m_chromaSent;
};
