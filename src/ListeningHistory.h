#pragma once

#include "TrackModel.h"

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

#include <utility>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

// What was listened to and when (history.json): one entry per play that counted (30 s, or half of a
// shorter track — PlayerController), with the seconds actually heard. Feeds "Recently played" and the
// stats page; the tracks are kept with it, so YouTube Music ones can be played again after a restart.
class ListeningHistory : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    // The yearly recap ("Wrapped"): changes when the account's plays from other devices arrive.
    Q_PROPERTY(int wrappedRevision READ wrappedRevision NOTIFY wrappedChanged)
    Q_PROPERTY(bool wrappedSyncing READ wrappedSyncing NOTIFY wrappedChanged)

public:
    static ListeningHistory *instance();
    static ListeningHistory *create(QQmlEngine *, QJSEngine *);

    int revision() const { return m_revision; }
    int wrappedRevision() const { return m_wrappedRevision; }
    bool wrappedSyncing() const { return m_wrappedSyncing; }

    // A play as the account keeps it: the track, when it started (ms) and the seconds heard.
    struct PlayRecord { Track track; qint64 at = 0; double seconds = 0; };
    // A play of the account (from any of its devices) as the server sends it: the track's key, see playKey().
    struct AccountPlay { QString key; qint64 at = 0; double seconds = 0; };

    // The id a track has in the account's plays: a local file's path stays on the computer, so it is
    // replaced by a hash of it; every other id is the same everywhere.
    static QString playKey(const Track &t);
    // This device's own plays after `after` (ms), oldest first — what OnlineService sends to the account.
    QList<PlayRecord> playsSince(qint64 after, int limit) const;
    qint64 lastOwnPlayAt() const;   // the latest play heard here (it may still be listened to), 0 without one

    void notePlay(const Track &t, double secondsSoFar);
    void addListening(const QString &id, double seconds);   // while the counted play goes on
    QStringList recentIds(int limit) const;                 // newest first, each track once
    // Plays on the account's other devices (OnlineService): they show in "Recently played" but not in
    // the stats, which only count what was heard here. Plays already known are skipped.
    void addRemote(const QList<std::pair<Track, qint64>> &plays);

    // "month", "year" or "all": totals, top artists / tracks / genres and listening by hour.
    Q_INVOKABLE QVariantMap stats(const QString &period) const;

    // The year whose recap can be opened today: from 4 December until the end of January, 0 otherwise.
    // EVERPLAY_WRAPPED_DATE=<yyyy-MM-dd> pretends it is another day (testing).
    Q_INVOKABLE int wrappedYear() const;
    // The year in review: this device's plays and those of the account's other devices put together.
    Q_INVOKABLE QVariantMap wrapped(int year) const;

    // OnlineService: the account's plays from the server (all its devices) for the recap.
    void setAccountPlays(const QList<AccountPlay> &plays, const QHash<QString, Track> &tracks, int devices);
    void setWrappedSyncing(bool on);

signals:
    void changed();
    void playNoted(const Track &t);   // a play that counted, for the account's history
    void wrappedChanged();

private:
    explicit ListeningHistory(QObject *parent = nullptr);

    struct Event { QString id; qint64 at = 0; double seconds = 0; };   // seconds < 0: played on another device

    void load();
    void importPlays();       // the first run: the plays the recommendations had counted
    void save() const;
    void keepStreamingTracks();

    QList<Event> m_events;            // oldest first
    QList<AccountPlay> m_accountPlays;        // the account's plays at the last fetch (not saved)
    QHash<QString, Track> m_accountTracks;    // the tracks they refer to, by key
    int m_accountDevices = 0;
    int m_wrappedRevision = 0;
    bool m_wrappedSyncing = false;
    mutable QVariantMap m_wrappedCache;
    mutable int m_wrappedCacheYear = 0;
    mutable int m_wrappedCacheRevision = -1;
    mutable int m_wrappedCacheAccount = -1;
    mutable int m_wrappedCacheGenres = -1;
    QHash<QString, Track> m_tracks;   // the tracks the events refer to
    QTimer m_saveTimer;
    int m_revision = 0;
};
