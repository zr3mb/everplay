#include "ListeningHistory.h"

#include "AppPaths.h"
#include "Library.h"
#include "soundcloud/SoundCloudService.h"
#include "openmusic/OpenMusicService.h"
#include "youtube/YouTubeService.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDate>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJSEngine>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <cstdlib>

namespace {

constexpr int kMaxEvents = 50000;
constexpr int kKeptTracks = 300;   // streaming tracks kept playable after a restart

QString historyFile() { return AppPaths::dataDir() + QStringLiteral("/history.json"); }

// Today, or the day EVERPLAY_WRAPPED_DATE=<yyyy-MM-dd> names (to see the recap before its time).
QDate wrappedToday()
{
    static const QByteArray forced = qgetenv("EVERPLAY_WRAPPED_DATE");
    if (!forced.isEmpty()) {
        const QDate d = QDate::fromString(QString::fromLatin1(forced), Qt::ISODate);
        if (d.isValid())
            return d;
    }
    return QDate::currentDate();
}

} // namespace

ListeningHistory *ListeningHistory::instance()
{
    static ListeningHistory *inst = new ListeningHistory;
    return inst;
}

ListeningHistory *ListeningHistory::create(QQmlEngine *, QJSEngine *)
{
    ListeningHistory *h = instance();
    QJSEngine::setObjectOwnership(h, QJSEngine::CppOwnership);
    return h;
}

ListeningHistory::ListeningHistory(QObject *parent)
    : QObject(parent)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(10000);
    connect(&m_saveTimer, &QTimer::timeout, this, &ListeningHistory::save);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        if (m_saveTimer.isActive())
            save();
    });
    load();
    QTimer::singleShot(0, this, &ListeningHistory::keepStreamingTracks);
}

void ListeningHistory::notePlay(const Track &t, double secondsSoFar)
{
    if (t.demo || t.id.isEmpty() || t.source == QLatin1String("radio"))
        return;
    m_events.append({ t.id, QDateTime::currentMSecsSinceEpoch(), secondsSoFar });
    if (m_events.size() > kMaxEvents)
        m_events.remove(0, m_events.size() - kMaxEvents);
    const bool streaming = (t.source == QLatin1String("youtube") || t.source == QLatin1String("soundcloud")
                            || OpenMusicService::isOpenSource(t.source))
                           && !m_tracks.contains(t.id);
    m_tracks.insert(t.id, t);
    if (streaming)
        keepStreamingTracks();
    ++m_revision;
    emit changed();
    emit playNoted(t);
    m_saveTimer.start();
}

void ListeningHistory::addRemote(const QList<std::pair<Track, qint64>> &plays)
{
    constexpr qint64 kSame = 3 * 60 * 1000;   // our own play, back from the server, is a few seconds apart
    bool added = false;
    for (const auto &[t, at] : plays) {
        if (t.id.isEmpty() || at <= 0)
            continue;
        const bool known = std::any_of(m_events.cbegin(), m_events.cend(), [&](const Event &e) {
            return e.id == t.id && std::abs(e.at - at) < kSame;
        });
        if (known)
            continue;
        const auto pos = std::upper_bound(m_events.begin(), m_events.end(), at,
                                          [](qint64 v, const Event &e) { return v < e.at; });
        m_events.insert(pos, { t.id, at, -1 });
        if (!m_tracks.contains(t.id))
            m_tracks.insert(t.id, t);
        added = true;
    }
    if (!added)
        return;
    if (m_events.size() > kMaxEvents)
        m_events.remove(0, m_events.size() - kMaxEvents);
    keepStreamingTracks();
    ++m_revision;
    emit changed();
    m_saveTimer.start();
}

void ListeningHistory::addListening(const QString &id, double seconds)
{
    if (m_events.isEmpty() || m_events.last().id != id || m_events.last().seconds < 0)
        return;
    m_events.last().seconds += seconds;
    if (!m_saveTimer.isActive())
        m_saveTimer.start();
}

QStringList ListeningHistory::recentIds(int limit) const
{
    QStringList ids;
    QSet<QString> seen;
    for (auto it = m_events.crbegin(); it != m_events.crend() && ids.size() < limit; ++it)
        if (!seen.contains(it->id)) {
            seen.insert(it->id);
            ids << it->id;
        }
    return ids;
}

void ListeningHistory::keepStreamingTracks()
{
    // YouTube Music tracks only live in the model while a search or a page shows them — the recent
    // ones are kept there like the recommendations, so "Recently played" can play them.
    QList<Track> keep, soundcloud, open;
    for (const QString &id : recentIds(kKeptTracks)) {
        const auto it = m_tracks.constFind(id);
        if (it != m_tracks.cend() && it->source == QLatin1String("youtube"))
            keep << *it;
        else if (it != m_tracks.cend() && it->source == QLatin1String("soundcloud"))
            soundcloud << *it;
        else if (it != m_tracks.cend() && OpenMusicService::isOpenSource(it->source))
            open << *it;
    }
    YouTubeService::instance()->setHistory(keep);
    SoundCloudService::instance()->setHistory(soundcloud);
    OpenMusicService::instance()->setHistory(open);
}

QVariantMap ListeningHistory::stats(const QString &period) const
{
    const QDate today = QDate::currentDate();
    qint64 from = 0;
    if (period == QLatin1String("month"))
        from = QDate(today.year(), today.month(), 1).startOfDay().toMSecsSinceEpoch();
    else if (period == QLatin1String("year"))
        from = QDate(today.year(), 1, 1).startOfDay().toMSecsSinceEpoch();

    struct Count { int plays = 0; double seconds = 0; QString name, cover, artistId, id; qint64 last = 0; };
    QHash<QString, Count> artists, tracks, genres;
    QList<double> hours(24, 0.0);
    QSet<QDate> days;
    double seconds = 0;
    int plays = 0;
    qint64 first = 0;
    Library *library = Library::instance();
    for (const Event &e : m_events) {
        if (e.at < from || e.seconds < 0)
            continue;
        const auto meta = m_tracks.constFind(e.id);
        if (meta == m_tracks.cend())
            continue;
        // The library's copy may know more (a cover, the artist's page) than what was kept.
        const int row = library->tracks()->rowOf(e.id);
        const Track *known = row >= 0 ? &library->tracks()->at(row) : nullptr;
        ++plays;
        seconds += e.seconds;
        if (!first)
            first = e.at;
        const QDateTime when = QDateTime::fromMSecsSinceEpoch(e.at);
        days.insert(when.date());
        hours[when.time().hour()] += e.seconds;

        const QString artist = TrackModel::primaryArtist(meta->artist);
        Count &a = artists[artist.toLower()];
        ++a.plays;
        a.seconds += e.seconds;
        a.name = artist;
        if (e.at >= a.last) {
            a.last = e.at;
            const QString cover = !meta->cover.isEmpty() ? meta->cover : known ? known->cover : QString();
            const QString artistId = !meta->artistId.isEmpty() ? meta->artistId : known ? known->artistId : QString();
            if (!cover.isEmpty())
                a.cover = cover;
            if (!artistId.isEmpty())
                a.artistId = artistId;
        }
        Count &t = tracks[e.id];
        ++t.plays;
        t.seconds += e.seconds;
        t.id = e.id;
        for (const QString &g : library->genresOf(*meta)) {
            Count &c = genres[g.toLower()];
            ++c.plays;
            c.name = g;
        }
    }

    auto top = [](const QHash<QString, Count> &all, int n) {
        QList<Count> list = all.values();
        std::sort(list.begin(), list.end(), [](const Count &a, const Count &b) {
            return a.plays != b.plays ? a.plays > b.plays : a.seconds > b.seconds;
        });
        return list.mid(0, n);
    };
    QVariantList topArtists, topTracks, topGenres, byHour;
    for (const Count &a : top(artists, 6))
        topArtists << QVariantMap { { "name", a.name }, { "plays", a.plays }, { "minutes", qRound(a.seconds / 60) },
                                    { "cover", a.cover }, { "artistId", a.artistId } };
    for (const Count &t : top(tracks, 10)) {
        const Track &meta = m_tracks.value(t.id);
        topTracks << QVariantMap { { "row", library->tracks()->rowOf(t.id) }, { "title", meta.title },
                                   { "artist", meta.artist }, { "cover", meta.cover }, { "plays", t.plays } };
    }
    int genrePlays = 0;
    for (const Count &g : std::as_const(genres))
        genrePlays += g.plays;
    for (const Count &g : top(genres, 6))
        topGenres << QVariantMap { { "name", g.name }, { "plays", g.plays },
                                   { "share", genrePlays > 0 ? double(g.plays) / genrePlays : 0.0 } };
    for (double h : std::as_const(hours))
        byHour << qRound(h / 60);
    return {
        { "minutes", qRound(seconds / 60) }, { "plays", plays }, { "tracks", int(tracks.size()) },
        { "artists", int(artists.size()) }, { "days", int(days.size()) },
        { "since", first ? QDateTime::fromMSecsSinceEpoch(first) : QDateTime() },
        { "topArtists", topArtists }, { "topTracks", topTracks }, { "topGenres", topGenres }, { "byHour", byHour },
    };
}

// ---- the yearly recap ----------------------------------------------------------------

QString ListeningHistory::playKey(const Track &t)
{
    if (t.source != QLatin1String("local"))
        return t.id;
    return QStringLiteral("local:")
           + QString::fromLatin1(QCryptographicHash::hash(t.id.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

QList<ListeningHistory::PlayRecord> ListeningHistory::playsSince(qint64 after, int limit) const
{
    QList<PlayRecord> out;
    auto it = std::upper_bound(m_events.cbegin(), m_events.cend(), after,
                               [](qint64 v, const Event &e) { return v < e.at; });
    for (; it != m_events.cend() && out.size() < limit; ++it) {
        if (it->seconds < 0)
            continue;   // played on another device: the account has it already
        const auto meta = m_tracks.constFind(it->id);
        if (meta == m_tracks.cend())
            continue;
        out.append({ meta.value(), it->at, it->seconds });
    }
    return out;
}

qint64 ListeningHistory::lastOwnPlayAt() const
{
    for (auto it = m_events.crbegin(); it != m_events.crend(); ++it)
        if (it->seconds >= 0)
            return it->at;
    return 0;
}

void ListeningHistory::setAccountPlays(const QList<AccountPlay> &plays, const QHash<QString, Track> &tracks, int devices)
{
    m_accountPlays = plays;
    m_accountTracks = tracks;
    m_accountDevices = devices;
    ++m_wrappedRevision;
    emit wrappedChanged();
}

void ListeningHistory::setWrappedSyncing(bool on)
{
    if (on == m_wrappedSyncing)
        return;
    m_wrappedSyncing = on;
    emit wrappedChanged();
}

int ListeningHistory::wrappedYear() const
{
    // From 4 December the year's recap is ready; January still shows the one of the year before.
    const QDate day = wrappedToday();
    if (day >= QDate(day.year(), 12, 4))
        return day.year();
    if (day.month() == 1)
        return day.year() - 1;
    return 0;
}

QVariantMap ListeningHistory::wrapped(int year) const
{
    Library *library = Library::instance();
    if (year == m_wrappedCacheYear && m_revision == m_wrappedCacheRevision
        && m_wrappedRevision == m_wrappedCacheAccount && library->genresRevision() == m_wrappedCacheGenres)
        return m_wrappedCache;

    const qint64 from = QDate(year, 1, 1).startOfDay().toMSecsSinceEpoch();
    const qint64 to = QDate(year + 1, 1, 1).startOfDay().toMSecsSinceEpoch();

    // The plays of the year: what was heard here, and what the account's other devices sent.
    struct Row { const Track *meta; QString key; qint64 at; double seconds; };
    QList<Row> rows;
    QSet<QString> mine;             // "<key>@<ms>" of the plays heard here: the account sends them back too
    QHash<QString, QString> keys;   // track id -> key (a path is hashed once)
    for (const Event &e : m_events) {
        if (e.at < from || e.at >= to || e.seconds < 0)
            continue;
        const auto meta = m_tracks.constFind(e.id);
        if (meta == m_tracks.cend())
            continue;
        auto k = keys.constFind(e.id);
        if (k == keys.cend())
            k = keys.insert(e.id, playKey(meta.value()));
        rows.append({ &meta.value(), k.value(), e.at, e.seconds });
        mine.insert(k.value() + QLatin1Char('@') + QString::number(e.at));
    }
    for (const AccountPlay &p : m_accountPlays) {
        if (p.at < from || p.at >= to)
            continue;
        const auto meta = m_accountTracks.constFind(p.key);
        if (meta == m_accountTracks.cend() || mine.contains(p.key + QLatin1Char('@') + QString::number(p.at)))
            continue;
        rows.append({ &meta.value(), p.key, p.at, std::max(0.0, p.seconds) });
    }
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.at < b.at; });

    struct Count { int plays = 0; double seconds = 0; QString name, artist, cover; };
    QHash<QString, Count> artists, tracks, genres;
    QList<double> hours(24, 0.0), months(12, 0.0);
    QHash<QDate, double> perDay;
    double seconds = 0;
    for (const Row &r : std::as_const(rows)) {
        const Track &t = *r.meta;
        const QDateTime when = QDateTime::fromMSecsSinceEpoch(r.at);
        seconds += r.seconds;
        hours[when.time().hour()] += r.seconds;
        months[when.date().month() - 1] += r.seconds;
        perDay[when.date()] += r.seconds;

        QString cover = t.cover;
        if (cover.isEmpty())
            if (const int row = library->tracks()->rowOf(t.id); row >= 0)
                cover = library->tracks()->at(row).cover;   // the library's copy may know the cover

        const QString artist = TrackModel::primaryArtist(t.artist);
        if (!artist.isEmpty()) {
            Count &a = artists[artist.toLower()];
            ++a.plays;
            a.seconds += r.seconds;
            a.name = artist;
            if (!cover.isEmpty())
                a.cover = cover;
        }
        Count &c = tracks[r.key];
        ++c.plays;
        c.seconds += r.seconds;
        c.name = t.title;
        c.artist = t.artist;
        if (!cover.isEmpty())
            c.cover = cover;
        for (const QString &g : library->genresOf(t)) {
            Count &gc = genres[g.toLower()];
            ++gc.plays;
            gc.seconds += r.seconds;
            gc.name = g;
        }
    }

    auto top = [](const QHash<QString, Count> &all, int n) {
        QList<Count> list = all.values();
        std::sort(list.begin(), list.end(), [](const Count &a, const Count &b) {
            return a.plays != b.plays ? a.plays > b.plays : a.seconds > b.seconds;
        });
        return list.mid(0, n);
    };
    QVariantList topArtists, topTracks, topGenres, byHour, byMonth;
    const QList<Count> bestArtists = top(artists, 5);
    for (const Count &a : bestArtists)
        topArtists << QVariantMap { { "name", a.name }, { "plays", a.plays }, { "minutes", qRound(a.seconds / 60) },
                                    { "cover", a.cover } };
    for (const Count &t : top(tracks, 5))
        topTracks << QVariantMap { { "title", t.name }, { "artist", t.artist }, { "plays", t.plays },
                                   { "minutes", qRound(t.seconds / 60) }, { "cover", t.cover } };
    int genrePlays = 0;
    for (const Count &g : std::as_const(genres))
        genrePlays += g.plays;
    for (const Count &g : top(genres, 5))
        topGenres << QVariantMap { { "name", g.name }, { "plays", g.plays },
                                   { "share", genrePlays > 0 ? double(g.plays) / genrePlays : 0.0 } };
    for (double h : std::as_const(hours))
        byHour << qRound(h / 60);
    for (double m : std::as_const(months))
        byMonth << qRound(m / 60);

    // The longest run of days with music, and the day with the most.
    QList<QDate> days = perDay.keys();
    std::sort(days.begin(), days.end());
    int streak = 0, run = 0;
    QDate previous, busiestDay;
    for (const QDate &d : std::as_const(days)) {
        run = previous.isValid() && previous.daysTo(d) == 1 ? run + 1 : 1;
        streak = std::max(streak, run);
        previous = d;
        if (!busiestDay.isValid() || perDay.value(d) > perDay.value(busiestDay))
            busiestDay = d;
    }
    const int busiestMonth = int(std::max_element(months.cbegin(), months.cend()) - months.cbegin());
    const int peakHour = int(std::max_element(hours.cbegin(), hours.cend()) - hours.cbegin());

    // When in the day the music is: the part of the day with the most minutes.
    const auto part = [&](std::initializer_list<int> list) {
        double sum = 0;
        for (int h : list)
            sum += hours.at(h);
        return sum;
    };
    const QList<std::pair<double, QString>> parts {
        { part({ 22, 23, 0, 1, 2, 3, 4 }), QStringLiteral("night") },
        { part({ 5, 6, 7, 8, 9, 10 }), QStringLiteral("morning") },
        { part({ 11, 12, 13, 14, 15, 16, 17 }), QStringLiteral("day") },
        { part({ 18, 19, 20, 21 }), QStringLiteral("evening") },
    };
    const QString daypart = std::max_element(parts.cbegin(), parts.cend(), [](const auto &a, const auto &b) {
                                return a.first < b.first;
                            })->second;

    QVariantMap first;
    if (!rows.isEmpty())
        first = QVariantMap { { "title", rows.first().meta->title }, { "artist", rows.first().meta->artist },
                  { "cover", rows.first().meta->cover }, { "at", QDateTime::fromMSecsSinceEpoch(rows.first().at) } };
    const double topShare = seconds > 0 && !bestArtists.isEmpty() ? bestArtists.first().seconds / seconds : 0.0;

    QVariantMap out {
        { "year", year }, { "plays", int(rows.size()) }, { "minutes", qRound(seconds / 60) },
        { "tracks", int(tracks.size()) }, { "artists", int(artists.size()) }, { "days", int(days.size()) },
        { "devices", std::max(1, m_accountDevices) },
        { "topArtists", topArtists }, { "topTracks", topTracks }, { "topGenres", topGenres },
        { "topArtistShare", qRound(topShare * 100) },
        { "byHour", byHour }, { "byMonth", byMonth }, { "peakHour", peakHour }, { "daypart", daypart },
        { "busiestMonth", busiestMonth }, { "streak", streak },
        { "busiestDay", busiestDay.isValid() ? QVariant(busiestDay) : QVariant() },
        { "busiestDayMinutes", busiestDay.isValid() ? qRound(perDay.value(busiestDay) / 60) : 0 },
        { "first", first },
    };
    m_wrappedCache = out;
    m_wrappedCacheYear = year;
    m_wrappedCacheRevision = m_revision;
    m_wrappedCacheAccount = m_wrappedRevision;
    m_wrappedCacheGenres = library->genresRevision();
    return out;
}

// ---- storage ----------------------------------------------------------------------

void ListeningHistory::load()
{
    QFile file(historyFile());
    if (!file.open(QIODevice::ReadOnly)) {
        // After startup: the import looks tracks up in the library, which may be what's creating us.
        QTimer::singleShot(0, this, [this] {
            importPlays();
            keepStreamingTracks();
            ++m_revision;
            emit changed();
        });
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    for (const QJsonValue &v : root.value("tracks").toArray()) {
        const Track t = YouTubeService::trackFromJson(v.toObject());
        if (!t.id.isEmpty())
            m_tracks.insert(t.id, t);
    }
    // Events as [id, ms, seconds] — compact, there can be tens of thousands.
    for (const QJsonValue &v : root.value("events").toArray()) {
        const QJsonArray e = v.toArray();
        if (e.size() >= 3 && m_tracks.contains(e.at(0).toString()))
            m_events.append({ e.at(0).toString(), qint64(e.at(1).toDouble()), e.at(2).toDouble() });
    }
}

void ListeningHistory::importPlays()
{
    // Before the history existed the recommendations counted plays (how many and the last one) — each
    // becomes that many entries at the last time, so the stats don't start empty.
    QFile file(AppPaths::dataDir() + QStringLiteral("/recommendations.json"));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonArray plays = QJsonDocument::fromJson(file.readAll()).object().value("plays").toArray();
    TrackModel *model = Library::instance()->tracks();
    for (const QJsonValue &v : plays) {
        const QJsonObject p = v.toObject();
        const QString id = p.value("id").toString();
        if (id.isEmpty())
            continue;
        Track t;
        if (const int row = model->rowOf(id); row >= 0) {
            t = model->at(row);
        } else {
            t.id = id;
            t.title = p.value("title").toString();
            t.artist = p.value("artist").toString();
            t.duration = p.value("duration").toInt();
            if (id.startsWith(QLatin1String("sc:"))) {
                t.source = QStringLiteral("soundcloud");
            } else if (id.startsWith(QLatin1String("ia:")) || id.startsWith(QLatin1String("wc:"))) {
                t.source = id.startsWith(QLatin1String("ia:")) ? QStringLiteral("archive") : QStringLiteral("commons");
                t.quality = QStringLiteral("FLAC");
            } else if (id.startsWith(QLatin1String("yt:"))) {
                t.source = QStringLiteral("youtube");
                t.path = id.mid(3);
            }
        }
        m_tracks.insert(id, t);
        const double heard = t.duration > 0 ? t.duration : 180;
        for (int i = 0; i < std::max(1, p.value("count").toInt()); ++i)
            m_events.append({ id, qint64(p.value("last").toDouble()), heard });
    }
    std::sort(m_events.begin(), m_events.end(), [](const Event &a, const Event &b) { return a.at < b.at; });
    if (!m_events.isEmpty())
        m_saveTimer.start();
}

void ListeningHistory::save() const
{
    QSet<QString> used;
    QJsonArray events;
    for (const Event &e : m_events) {
        used.insert(e.id);
        events.append(QJsonArray { e.id, double(e.at), qRound(e.seconds * 10) / 10.0 });
    }
    QJsonArray tracks;
    for (const QString &id : std::as_const(used))
        tracks.append(YouTubeService::trackJson(m_tracks.value(id)));
    QSaveFile file(historyFile());
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonObject { { "version", 1 }, { "tracks", tracks }, { "events", events } })
                   .toJson(QJsonDocument::Compact));
    file.commit();
}
