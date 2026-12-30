//
// Author  : Sylvain Deguire (VA2OPS)
// Date    : May 2026
// Purpose : Pat Winlink REST + WebSocket client
//

#pragma once

#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QWebSocket>
#include <QJsonObject>
#include <QJsonArray>
#include <QUrl>

class PatClient : public QObject
{
    Q_OBJECT

public:
    explicit PatClient(const QString &baseUrl = "http://localhost:8080", QObject *parent = nullptr);

    QString baseUrl() const { return m_baseUrl; }
    void    setFormInstanceCookie(const QString &key);
    // The form key must not outlive its form: Pat checks it on EVERY message
    // posted afterwards (unknown key -> the send is refused; known key -> that
    // form's files are attached again).
    void    clearFormInstanceCookie();
    QString myCall() const { return m_myCall; }      // this station's callsign, once Pat's config was read

    // Mailbox
    void fetchMailbox(const QString &box);           // in / out / sent / archive
    void fetchMessage(const QString &box, const QString &mid);
    void deleteMessage(const QString &box, const QString &mid);
    void markRead(const QString &box, const QString &mid);
    void archiveMessage(const QString &box, const QString &mid);                 // moves it to the Archive
    void saveAttachment(const QString &box, const QString &mid,
                        const QString &name, const QString &destPath);           // one attached file -> a file on disk
    void sendPromptResponse(const QString &id, const QString &value);            // answer to a question Pat asked
    void postMessage(const QString &to, const QString &subject, const QString &body,
                     const QString &cc = {}, const QStringList &attachments = {},
                     bool p2pOnly = false);

    // Connect
    void fetchRmsList(const QString &band = {}, const QString &mode = {}, bool forceDownload = false);
    void connect(const QString &connectUrl);
    void qsy(const QString &transport, const QString &freqKhz); // tune rig only (POST /api/qsy), no connect
    void disconnect();
    void fetchStatus();

    // Position
    void fetchPosition();
    void postPositionReport(const QJsonObject &pos);

    // Forms
    void updateFormTemplates();
    void fetchFormCatalog();
    void fetchFormData();    // GET /api/form — retrieves the most recently submitted form body

    // Config (for P2P Listen mode)
    void fetchConfig();                              // GET /api/config → configReady
    void updateConfigListen(const QStringList &modems); // PUT /api/config with new Listen[]
    void reloadConfig();                             // POST /api/reload — no restart needed

    // WebSocket
    void connectWebSocket();
    bool isWebSocketConnected() const;

signals:
    void wsConnectedNow();          // emitted from onWsConnected so headless callers can wait for WS
    void mailboxReady(const QString &box, const QJsonArray &messages);
    void messageReady(const QString &box, const QString &mid, const QJsonObject &message);
    void messageDeleted(const QString &box, const QString &mid);
    void messageArchived(const QString &box, const QString &mid);
    void messageArchiveFailed(const QString &detail);
    void attachmentSaved(const QString &name, const QString &destPath);
    void attachmentFailed(const QString &name, const QString &detail);
    void rmsListFailed(const QString &detail);       // the station list itself could not be fetched
    void messagePosted();
    void messagePostFailed(const QString &detail);
    void rmsListReady(const QJsonArray &stations);
    void statusReady(const QJsonObject &status);
    // Fired when the /api/connect long-poll returns — i.e. Pat's session
    // goroutine has fully finished and all received mail is written to disk.
    // `error` is empty on a clean HTTP 200 finish, or carries the transport
    // error string (Pat returns HTTP 500 even on clean termination). This is
    // the authoritative end-of-session signal for headless missions.
    void connectFinished(const QString &error);
    // Result of qsy(): httpStatus is Pat's answer (200 tuned, 503 no rig
    // control for that transport, 500 rig control failed, 0 Pat unreachable).
    void qsyFinished(const QString &transport, const QString &freqKhz,
                     int httpStatus, const QString &detail);
    void positionReady(const QJsonObject &pos);
    void formTemplatesUpdated();
    void formCatalogReady(const QJsonObject &catalog);
    void formDataReady(const QString &to, const QString &cc,
                       const QString &subject, const QString &body);
    void wsEvent(const QJsonObject &event);
    // Fired when Pat's WebSocket reports a mailbox directory change
    // (Pat emits { "UpdateMailbox": true } from its fsnotify watcher).
    // Debounced by Pat to ~100ms. Views should call their own refresh().
    void mailboxUpdated();
    void configReady(const QJsonObject &config);
    void configUpdated();
    void configReloaded();
    void error(const QString &message);
    // One "failed" signal per request that a window waits on, with Pat's own words.
    void positionFailed(const QString &detail);
    void positionReportPosted();
    void positionReportFailed(const QString &detail);
    void formCatalogFailed(const QString &detail);
    void formTemplatesUpdateFailed(const QString &detail);
    void messageDeleteFailed(const QString &box, const QString &mid, const QString &detail);
    void messageLoadFailed(const QString &box, const QString &mid, const QString &detail);

private slots:
    void onWsConnected();
    void onWsDisconnected();
    void onWsTextMessageReceived(const QString &message);
    void onWsError(QAbstractSocket::SocketError err);

private:
    QNetworkReply *get(const QString &path);
    QNetworkReply *post(const QString &path, const QByteArray &body = {});
    QNetworkReply *del(const QString &path);
    void handleReply(QNetworkReply *reply, std::function<void(const QByteArray &)> handler);
    // Same, and `failed` is told why (Pat's answer text when it gave one).
    void handleReply(QNetworkReply *reply, std::function<void(const QByteArray &)> handler,
                     std::function<void(const QString &)> failed);

    QNetworkAccessManager *m_nam;
    QWebSocket            *m_ws;
    QString                m_baseUrl;
    QString                m_wsUrl;
    QString                m_formKey;                // the form key now in the cookie jar ("" = none)
    QString                m_myCall;
};
