//
// Author  : Sylvain Deguire (VA2OPS)
// Date    : May 2026
// Purpose : Pat Winlink REST + WebSocket client
//

#include "PatClient.h"
#include <QNetworkRequest>
#include <QHttpMultiPart>
#include <QHttpPart>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QUrl>
#include <QTimer>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QNetworkCookie>
#include <QNetworkCookieJar>

PatClient::PatClient(const QString &baseUrl, QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
    , m_ws(new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this))
    , m_baseUrl(baseUrl)
{
    QObject::connect(m_ws, &QWebSocket::connected,          this, &PatClient::onWsConnected);
    QObject::connect(m_ws, &QWebSocket::disconnected,       this, &PatClient::onWsDisconnected);
    QObject::connect(m_ws, &QWebSocket::textMessageReceived,this, &PatClient::onWsTextMessageReceived);
    QObject::connect(m_ws, &QWebSocket::errorOccurred,      this, &PatClient::onWsError);
}

// ── Mailbox ──────────────────────────────────────────────────────────────────

void PatClient::fetchMailbox(const QString &box)
{
    auto *reply = get("/api/mailbox/" + box);
    handleReply(reply, [this, box](const QByteArray &data) {
        QJsonParseError err;
        auto doc = QJsonDocument::fromJson(data, &err);
        if (err.error != QJsonParseError::NoError) {
            emit error("mailbox parse error: " + err.errorString());
            return;
        }
        emit mailboxReady(box, doc.array());
    });
}

void PatClient::fetchMessage(const QString &box, const QString &mid)
{
    auto *reply = get("/api/mailbox/" + box + "/" + mid);
    handleReply(reply, [this, box, mid](const QByteArray &data) {
        QJsonParseError err;
        auto doc = QJsonDocument::fromJson(data, &err);
        if (err.error != QJsonParseError::NoError) {
            emit error("message parse error: " + err.errorString());
            return;
        }
        emit messageReady(box, mid, doc.object());
    }, [this, box, mid](const QString &d) { emit messageLoadFailed(box, mid, d); });
}

void PatClient::deleteMessage(const QString &box, const QString &mid)
{
    auto *reply = del("/api/mailbox/" + box + "/" + mid);
    handleReply(reply, [this, box, mid](const QByteArray &) {
        emit messageDeleted(box, mid);
    }, [this, box, mid](const QString &d) { emit messageDeleteFailed(box, mid, d); });
}

void PatClient::markRead(const QString &box, const QString &mid)
{
    // Pat expects JSON body {"Read": true} and a content-type header — an
    // empty POST returns 400 and the read state never changes.
    QNetworkRequest req(QUrl(m_baseUrl + "/api/mailbox/" + box + "/" + mid + "/read"));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QByteArray body = "{\"Read\":true}";
    auto *reply = m_nam->post(req, body);
    handleReply(reply, [](const QByteArray &) {});
}

void PatClient::postMessage(const QString &to, const QString &subject, const QString &body,
                             const QString &cc, const QStringList &attachments,
                             bool p2pOnly)
{
    auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);

    auto addPart = [&](const QString &name, const QString &value) {
        QHttpPart part;
        part.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QVariant(QString("form-data; name=\"%1\"").arg(name)));
        part.setBody(value.toUtf8());
        multi->append(part);
    };

    addPart("to", to);
    addPart("subject", subject);
    addPart("body", body);
    addPart("date", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    if (!cc.isEmpty()) addPart("cc", cc);
    // Pat's api/mailbox.go: reads "p2ponly" form field, sets X-P2POnly
    // header when non-empty. Message with that header is delivered only
    // during peer-to-peer ARQ sessions, never over an RMS/CMS session.
    if (p2pOnly) addPart("p2ponly", "true");
    // The form that goes with this message (if one was filled): Pat 1.1.0
    // finds it by this field; Pat 1.0.0 finds it by the cookie and ignores
    // the field. Both are given, so one app works with both.
    if (!m_formKey.isEmpty()) addPart("forminstance", m_formKey);

    // Every attachment must be readable NOW. A file that cannot be opened
    // (USB stick pulled out) used to be left out without a word, and the
    // message was queued and reported as sent without it.
    for (const QString &path : attachments) {
        QFile probe(path);
        if (!probe.open(QIODevice::ReadOnly)) {
            const QString detail = QString("The attached file \"%1\" cannot be read (%2). "
                                           "The message was NOT queued.").arg(QFileInfo(path).fileName(), probe.errorString());
            delete multi;
            emit messagePostFailed(detail);
            return;
        }
    }

    // Attachments — Pat reads file parts with field name "files"
    for (const QString &path : attachments) {
        QFile *file = new QFile(path);
        if (!file->open(QIODevice::ReadOnly)) { delete file; continue; }
        QFileInfo fi(path);
        QHttpPart filePart;
        filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
            QVariant(QString("form-data; name=\"files\"; filename=\"%1\"").arg(fi.fileName())));
        filePart.setHeader(QNetworkRequest::ContentTypeHeader,
                           QVariant("application/octet-stream"));
        filePart.setBodyDevice(file);
        file->setParent(multi);  // multi owns the file now
        multi->append(filePart);
    }

    QNetworkRequest req(QUrl(m_baseUrl + "/api/mailbox/out"));
    auto *reply = m_nam->post(req, multi);
    multi->setParent(reply);

    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            QString detail = reply->errorString();
            QByteArray body = reply->readAll();
            if (!body.isEmpty()) detail += " — " + QString::fromUtf8(body).trimmed();
            emit messagePostFailed(detail);
            emit error(detail);
            return;
        }
        clearFormInstanceCookie();        // the form (if any) has gone out with this message
        emit messagePosted();
    });
}

void PatClient::archiveMessage(const QString &box, const QString &mid)
{
    // Pat moves a message when it is "posted" to the target mailbox with the
    // header naming where it is now.
    QNetworkRequest req(QUrl(m_baseUrl + "/api/mailbox/archive"));
    req.setRawHeader("X-Pat-SourcePath", ("/api/mailbox/" + box + "/" + mid).toUtf8());
    QNetworkReply *reply = m_nam->post(req, QByteArray());
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, box, mid]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            QString detail = reply->errorString();
            const QByteArray body = reply->readAll();
            if (!body.isEmpty()) detail += " - " + QString::fromUtf8(body).trimmed();
            emit messageArchiveFailed(detail);
            return;
        }
        emit messageArchived(box, mid);
    });
}

void PatClient::saveAttachment(const QString &box, const QString &mid,
                               const QString &name, const QString &destPath)
{
    QNetworkReply *reply = m_nam->get(QNetworkRequest(QUrl(
        m_baseUrl + "/api/mailbox/" + box + "/" + mid + "/" + QString::fromUtf8(QUrl::toPercentEncoding(name)))));
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, name, destPath]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) { emit attachmentFailed(name, reply->errorString()); return; }
        QFile out(destPath);
        const QByteArray data = reply->readAll();
        if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size()) {
            emit attachmentFailed(name, out.errorString());
            return;
        }
        out.close();
        emit attachmentSaved(name, destPath);
    });
}

void PatClient::sendPromptResponse(const QString &id, const QString &value)
{
    if (!m_ws || m_ws->state() != QAbstractSocket::ConnectedState) {
        emit error("The answer could not be sent to Pat: the live link is down.");
        return;
    }
    QJsonObject resp; resp["id"] = id; resp["value"] = value;
    QJsonObject msg;  msg["prompt_response"] = resp;
    m_ws->sendTextMessage(QString::fromUtf8(QJsonDocument(msg).toJson(QJsonDocument::Compact)));
}

// ── Connect ───────────────────────────────────────────────────────────────────

void PatClient::fetchRmsList(const QString &band, const QString &mode, bool forceDownload)
{
    QString path = "/api/rmslist";
    QStringList params;
    if (!band.isEmpty())  params << "band=" + band;
    if (!mode.isEmpty())  params << "mode=" + mode;
    if (forceDownload)    params << "force-download=true";
    if (!params.isEmpty()) path += "?" + params.join("&");

    auto *reply = get(path);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit rmsListFailed(reply->errorString());
            emit error(reply->errorString());
            return;
        }
        QJsonParseError err;
        auto doc = QJsonDocument::fromJson(reply->readAll(), &err);
        if (err.error != QJsonParseError::NoError) {
            emit rmsListFailed("rmslist parse error: " + err.errorString());
            emit error("rmslist parse error: " + err.errorString());
            return;
        }
        emit rmsListReady(doc.array());
    });
}

void PatClient::connect(const QString &connectUrl)
{
    // Pat expects GET /api/connect?url=<encoded connect URL>. This is a
    // BLOCKING long-poll: Pat does not return until its session goroutine has
    // fully finished — including writing every received message to the inbox
    // on disk. So this reply is the authoritative end-of-session signal, for
    // both a clean finish (HTTP 200) and Pat's clean-termination HTTP 500.
    // Headless missions key completion off connectFinished rather than sniffing
    // the log for QRT/QSX, which a real WL2K mail session never emits.
    QString path = "/api/connect?url=" + QUrl::toPercentEncoding(connectUrl);
    // Sent as a POST: Pat 1.1.0 accepts connect ONLY as a POST (a GET is
    // refused), and Pat 1.0.0 takes either. The address stays in the URL,
    // where both versions read it.
    QNetworkRequest creq(QUrl(m_baseUrl + path));
    creq.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    QNetworkReply *reply = m_nam->post(creq, QByteArray());
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        const bool netErr = (reply->error() != QNetworkReply::NoError);
        const QString detail = netErr ? reply->errorString() : QString();
        emit connectFinished(detail);
        // Preserve existing interactive behaviour: surface a transport error to
        // the dashboard exactly as handleReply used to (Pat's benign HTTP 500
        // on clean termination already flowed through here before).
        if (netErr) emit error(detail);
        // Push a disconnected status so any open console closes cleanly.
        QJsonObject status;
        status["connected"]   = false;
        status["dialing"]     = false;
        status["remote_addr"] = QString();
        emit statusReady(status);
    });
}

void PatClient::qsy(const QString &transport, const QString &freqKhz)
{
    // POST /api/qsy {"transport":"<modem>","freq":<kHz>} — tunes the rig via
    // Pat's rigcontrol WITHOUT connecting. freq is a bare JSON number in kHz
    // (same unit as the connect-URL ?freq= value). Fire-and-forget: if the
    // transport has no rigcontrol Pat returns 503 and the rig just doesn't move.
    const QByteArray body = QString("{\"transport\":\"%1\",\"freq\":%2}")
                                .arg(transport, freqKhz).toUtf8();
    QNetworkReply *reply = post("/api/qsy", body);
    QObject::connect(reply, &QNetworkReply::finished, this,
        [this, reply, transport, freqKhz]() {
        reply->deleteLater();
        const int status =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString detail = (reply->error() != QNetworkReply::NoError)
                                   ? reply->errorString() : QString();
        emit qsyFinished(transport, freqKhz, status, detail);
    });
}

void PatClient::disconnect()
{
    auto *reply = post("/api/disconnect");
    handleReply(reply, [](const QByteArray &) {});
}

// ── Config (P2P Listen mode) ─────────────────────────────────────────────────

void PatClient::fetchConfig()
{
    auto *reply = get("/api/config");
    handleReply(reply, [this](const QByteArray &data) {
        QJsonParseError err;
        auto doc = QJsonDocument::fromJson(data, &err);
        if (err.error != QJsonParseError::NoError) {
            emit error("config parse error: " + err.errorString());
            return;
        }
        m_myCall = doc.object().value("mycall").toString().trimmed().toUpper();
        emit configReady(doc.object());
    });
}

void PatClient::updateConfigListen(const QStringList &modems)
{
    // Pat's /api/config PUT replaces the WHOLE config — but the config body
    // is huge (radios, hamlib rigs, addresses, etc.) and getting it wrong
    // could brick sensitive settings. Safer path: fetch current config,
    // splice in only the new Listen[] array, PUT the modified object back.
    // Chain: GET current → PUT with only Listen changed → POST /api/reload.
    auto *getReply = get("/api/config");
    handleReply(getReply, [this, modems](const QByteArray &data) {
        QJsonParseError err;
        auto doc = QJsonDocument::fromJson(data, &err);
        if (err.error != QJsonParseError::NoError) {
            emit error("config parse error: " + err.errorString());
            return;
        }
        QJsonObject cfg = doc.object();
        QJsonArray listenArr;
        for (const QString &m : modems) listenArr.append(m);
        cfg["listen"] = listenArr;

        QByteArray body = QJsonDocument(cfg).toJson(QJsonDocument::Compact);
        QNetworkRequest req(QUrl(m_baseUrl + "/api/config"));
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        auto *putReply = m_nam->put(req, body);
        handleReply(putReply, [this](const QByteArray &) {
            emit configUpdated();
            // Pat's config change doesn't take effect until reload.
            reloadConfig();
        });
    });
}

void PatClient::reloadConfig()
{
    auto *reply = post("/api/reload");
    handleReply(reply, [this](const QByteArray &) {
        emit configReloaded();
    });
}

void PatClient::fetchStatus()
{
    auto *reply = get("/api/status");
    handleReply(reply, [this](const QByteArray &data) {
        QJsonParseError err;
        auto doc = QJsonDocument::fromJson(data, &err);
        if (err.error != QJsonParseError::NoError) {
            emit error("status parse error: " + err.errorString());
            return;
        }
        emit statusReady(doc.object());
    });
}

// ── Position ──────────────────────────────────────────────────────────────────

void PatClient::fetchPosition()
{
    auto *reply = get("/api/current_gps_position");
    handleReply(reply, [this](const QByteArray &data) {
        QJsonParseError err;
        auto doc = QJsonDocument::fromJson(data, &err);
        if (err.error != QJsonParseError::NoError) {
            emit error("position parse error: " + err.errorString());
            return;
        }
        emit positionReady(doc.object());
    }, [this](const QString &d) { emit positionFailed(d); });
}

void PatClient::postPositionReport(const QJsonObject &pos)
{
    QByteArray body = QJsonDocument(pos).toJson(QJsonDocument::Compact);
    auto *reply = post("/api/posreport", body);
    handleReply(reply, [this](const QByteArray &) { emit positionReportPosted(); },
                [this](const QString &d) { emit positionReportFailed(d); });
}

// ── Forms ─────────────────────────────────────────────────────────────────────

void PatClient::setFormInstanceCookie(const QString &key)
{
    QUrl url(m_baseUrl);
    QString host = url.host();
    if (host.isEmpty()) host = "localhost";
    QNetworkCookie cookie("forminstance", key.toUtf8());
    cookie.setDomain(host);
    cookie.setPath("/");
    m_nam->cookieJar()->setCookiesFromUrl({cookie}, url);
    m_formKey = key;
}

void PatClient::clearFormInstanceCookie()
{
    if (m_formKey.isEmpty()) return;
    QUrl url(m_baseUrl);
    QString host = url.host();
    if (host.isEmpty()) host = "localhost";
    Q_UNUSED(host);
    // Removed as the jar itself holds it (the jar may store the domain in its
    // own spelling, so the cookie is taken from the jar, not rebuilt here).
    for (const QNetworkCookie &c : m_nam->cookieJar()->cookiesForUrl(url))
        if (c.name() == "forminstance") m_nam->cookieJar()->deleteCookie(c);
    m_formKey.clear();
}

void PatClient::fetchFormData()
{
    // The key of the form is given in the address (Pat 1.1.0 reads it there
    // and no longer looks at the cookie; Pat 1.0.0 uses the cookie, still set).
    auto *reply = get(m_formKey.isEmpty()
                          ? QStringLiteral("/api/form")
                          : "/api/form?forminstance=" + QString::fromUtf8(QUrl::toPercentEncoding(m_formKey)));
    handleReply(reply, [this](const QByteArray &data) {
        QJsonParseError err;
        auto doc = QJsonDocument::fromJson(data, &err);
        if (err.error != QJsonParseError::NoError) {
            emit error("form data parse error: " + err.errorString());
            return;
        }
        QJsonObject o = doc.object();
        emit formDataReady(
            o.value("msg_to").toString(),
            o.value("msg_cc").toString(),
            o.value("msg_subject").toString(),
            o.value("msg_body").toString()
        );
    });
}

void PatClient::fetchFormCatalog()
{
    auto *reply = get("/api/formcatalog");
    handleReply(reply, [this](const QByteArray &data) {
        QJsonParseError err;
        auto doc = QJsonDocument::fromJson(data, &err);
        if (err.error != QJsonParseError::NoError) {
            emit error("formcatalog parse error: " + err.errorString());
            return;
        }
        emit formCatalogReady(doc.object());
    }, [this](const QString &d) { emit formCatalogFailed(d); });
}

void PatClient::updateFormTemplates()
{
    auto *reply = post("/api/formsUpdate");
    handleReply(reply, [this](const QByteArray &) {
        emit formTemplatesUpdated();
    }, [this](const QString &d) { emit formTemplatesUpdateFailed(d); });
}

// ── WebSocket ─────────────────────────────────────────────────────────────────

void PatClient::connectWebSocket()
{
    QString wsUrl = m_baseUrl;
    wsUrl.replace("http://", "ws://").replace("https://", "wss://");
    // Remembered BEFORE the first try: if Pat is not up yet, the retry (2 s
    // after each failure) needs it - without it the live log never came.
    m_wsUrl = wsUrl + "/ws";
    m_ws->open(QUrl(m_wsUrl));
}

void PatClient::onWsConnected()
{
    m_wsUrl = m_baseUrl;
    m_wsUrl.replace("http://", "ws://").replace("https://", "wss://");
    m_wsUrl += "/ws";
    emit wsConnectedNow();
    if (m_myCall.isEmpty()) fetchConfig();     // this station's callsign, for Reply All
}

bool PatClient::isWebSocketConnected() const
{
    return m_ws && m_ws->state() == QAbstractSocket::ConnectedState;
}

void PatClient::onWsDisconnected()
{
    // Reconnect after 2 seconds
    QTimer::singleShot(2000, this, [this]() {
        if (!m_wsUrl.isEmpty())
            m_ws->open(QUrl(m_wsUrl));
    });
}

void PatClient::onWsTextMessageReceived(const QString &message)
{
    QJsonParseError err;
    auto doc = QJsonDocument::fromJson(message.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError) return;
    const QJsonObject obj = doc.object();
    emit wsEvent(obj);
    // Fast-path the mailbox-change event so views don't have to peek
    // at every wsEvent to notice new mail. Pat emits this on any
    // fs change under inbox/outbox/sent/archive (debounced 100ms).
    if (obj.value("UpdateMailbox").toBool(false))
        emit mailboxUpdated();
}

void PatClient::onWsError(QAbstractSocket::SocketError)
{
    emit error("WebSocket: " + m_ws->errorString());
}

// ── Helpers ───────────────────────────────────────────────────────────────────

QNetworkReply *PatClient::get(const QString &path)
{
    QNetworkRequest req(QUrl(m_baseUrl + path));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    return m_nam->get(req);
}

QNetworkReply *PatClient::post(const QString &path, const QByteArray &body)
{
    QNetworkRequest req(QUrl(m_baseUrl + path));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    return m_nam->post(req, body);
}

QNetworkReply *PatClient::del(const QString &path)
{
    QNetworkRequest req(QUrl(m_baseUrl + path));
    return m_nam->deleteResource(req);
}

void PatClient::handleReply(QNetworkReply *reply, std::function<void(const QByteArray &)> handler)
{
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, handler]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit error(reply->errorString());
            return;
        }
        handler(reply->readAll());
    });
}

void PatClient::handleReply(QNetworkReply *reply, std::function<void(const QByteArray &)> handler,
                            std::function<void(const QString &)> failed)
{
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, handler, failed]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            // Pat's own words when it answered (an HTTP error carries a text), else the network's.
            QString detail = QString::fromUtf8(reply->readAll()).trimmed();
            if (detail.isEmpty() || detail.size() > 300) detail = reply->errorString();
            failed(detail);
            emit error(detail);
            return;
        }
        handler(reply->readAll());
    });
}
