#pragma once

#include <QHash>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUdpSocket>
#include <QVariantList>
#include <QWebSocketServer>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;
class QWebSocket;

// Everplay on the other computers of the home network, found without an account and played from one another
// directly (OnlineService treats a linked one like a device of the account).
// Finding: each Everplay says "I'm here" (its id, name and port) in a UDP broadcast every few seconds.
// Linking: a WebSocket between the two. Nothing is told or obeyed before both have proved they know a common
// secret, by an HMAC of the other side's nonce. The secret comes from pairing — the person at the other computer
// allows it once — or, for devices of the same account, through the server (accountKey), with no question.
// The link itself isn't encrypted: it carries what plays and player commands, for a home network.
class LanLink : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Lan)
    QML_SINGLETON

    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    // Computers found but not linked: { id, name, waiting (asked, no answer yet) }
    Q_PROPERTY(QVariantList found READ found NOTIFY changed)
    Q_PROPERTY(QString requestName READ requestName NOTIFY requestChanged)   // who asks to be allowed, "" = nobody
    Q_PROPERTY(QStringList paired READ paired NOTIFY changed)                // names of the computers allowed so far

public:
    static constexpr quint16 kBeaconPort = 47821;
    static constexpr quint16 kLinkPort = 47822;

    static LanLink *instance();
    static LanLink *create(QQmlEngine *, QJSEngine *);

    void start(const QString &name);
    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    QVariantList found() const;
    QString requestName() const;
    QStringList paired() const;

    Q_INVOKABLE void connectTo(const QString &id);   // asks that computer to be allowed
    Q_INVOKABLE void answer(bool allow);
    Q_INVOKABLE void forgetAll();                    // every computer allowed so far has to ask again

    // This device's id on the server and the keys of the account's other devices (device id -> key).
    void setAccount(const QString &deviceId, const QHash<QString, QString> &keys);
    QString accountKey() const { return m_accountKey; }

    struct Peer { QString id, name, device; };
    QList<Peer> linked() const;
    bool isLinked(const QString &id) const;
    void send(const QString &id, const QJsonObject &message);

signals:
    void changed();
    void requestChanged();
    void linkedChanged();
    void refused(const QString &name);   // the person there said no
    // "at" in the message, if any, is on this computer's clock already.
    void received(const QString &id, const QJsonObject &message);

private:
    explicit LanLink(QObject *parent = nullptr);

    struct Seen
    {
        QString name, device;
        QHostAddress address;
        quint16 port = 0;
        qint64 at = 0;
        int beacons = 0;
    };
    struct Link
    {
        QWebSocket *ws = nullptr;
        bool outgoing = false;
        bool ready = false;          // both sides are proved
        bool pairing = false;        // the person asked for this link: pair when there's no secret yet
        QString id, name, device;
        QString nonce;               // ours, for the other side to sign
        QString theirNonce;
        qint64 heardAt = 0;
        qint64 offset = 0;           // their clock - ours (ms), from the quickest round trip
        qint64 bestRtt = -1;
        int pings = 0;
    };

    void open();
    void close();
    void beacon();
    void readBeacons();
    void dial(const QString &id, bool pairing);
    void add(QWebSocket *ws, Link link);
    void onText(QWebSocket *ws, const QString &text);
    void makeReady(QWebSocket *ws);
    void beat();
    Link *of(QWebSocket *ws);
    Link *ready(const QString &id);
    void write(QWebSocket *ws, const QJsonObject &message);
    QStringList secretsFor(const QString &id, const QString &device, bool outgoing) const;
    QString sign(const QString &secret, const QString &nonce, const QString &signer) const;
    void saveSecret(const QString &id, const QString &name, const QString &secret);

    bool m_enabled = true;
    bool m_started = false;
    QString m_id;
    QString m_name;
    QString m_device;
    QString m_accountKey;
    QHash<QString, QString> m_accountKeys;
    QHash<QString, QPair<QString, QString>> m_secrets;   // paired computers: id -> (secret, name)
    QUdpSocket m_udp;
    QWebSocketServer m_server;
    QHash<QString, Seen> m_seen;
    QList<Link> m_links;
    QPointer<QWebSocket> m_request;                      // the link waiting for the person's answer
    QTimer m_beaconTimer;
    QTimer m_beatTimer;
};
