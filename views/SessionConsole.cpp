//
// Author  : Sylvain Deguire (VA2OPS)
// Date    : May 2026
// Purpose : Session console — shows live protocol exchange during Winlink connect
//

#include "Theme.h"
#include "SessionConsole.h"
#include "../TouchStyle.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QDateTime>
#include <QJsonObject>
#include <QScrollBar>
#include <QCloseEvent>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QInputDialog>

SessionConsole::SessionConsole(PatClient *client, bool touchMode, QWidget *parent)
    : QDialog(parent)
    , m_client(client)
    , m_touchMode(touchMode)
{
    setWindowTitle("Winlink Session");
    setMinimumSize(700, touchMode ? 360 : 260);

    int labelPt   = touchMode ? 13 : 10;
    int statusPt  = touchMode ? 15 : 11;
    int consolePt = touchMode ? 11 : 9;
    int progressH = touchMode ? 22 : 16;

    setStyleSheet(QString(
        "QDialog        { background: #0d0d0d; color: #e0e0e0; }"
        "QLabel         { color: #e0e0e0; font-size: %1pt; }"
        "QLabel#status  { font-size: %2pt; font-weight: bold; }"
        "QProgressBar   { background: #1a1a1a; border: 1px solid #333; border-radius: 4px; height: %3px; }"
        "QProgressBar::chunk { background: " + patTheme::accent() + "; border-radius: 3px; }"
        "QPlainTextEdit { background: #0a0a0a; color: #00cc44; font-family: Monospace;"
        "                 font-size: %4pt; border: 1px solid #1a1a1a; border-radius: 4px; }"
        "QPushButton    { border: none; border-radius: 6px; padding: 6px 18px; font-size: 10pt; }"
    ).arg(labelPt).arg(statusPt).arg(progressH).arg(consolePt));

    // ── Status bar ─────────────────────────────────────────────────────────────
    m_statusLabel = new QLabel("Connecting...");
    m_statusLabel->setObjectName("status");

    m_midLabel = new QLabel("");
    m_midLabel->setStyleSheet("color: #888888; font-size: 9pt;");

    auto *statusRow = new QHBoxLayout();
    statusRow->addWidget(m_statusLabel);
    statusRow->addStretch();
    statusRow->addWidget(m_midLabel);

    // ── Progress bar ───────────────────────────────────────────────────────────
    m_progressBar = new QProgressBar();
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setTextVisible(true);
    m_progressBar->setFormat("%p%  %v / %m bytes");
    m_progressBar->hide();

    // ── Console ────────────────────────────────────────────────────────────────
    m_console = new QPlainTextEdit();
    m_console->setReadOnly(true);
    m_console->setMaximumBlockCount(2000);
    m_console->setMaximumHeight(touchMode ? 150 : 110);

    // ── QSY-fail banner + retry button (hidden until PAT log shows hamlib error) ─
    m_qsyErrorBanner = new QLabel(
        "⚠ QSY failed — radio isn't responding to CAT. If you've already tuned "
        "the radio to the RMS frequency, click Skip QSY & Retry to reconnect "
        "without asking hamlib to change the frequency.");
    m_qsyErrorBanner->setWordWrap(true);
    m_qsyErrorBanner->setStyleSheet(
        "background: #4a1a1a; color: #ffb0b0; border: 1px solid #7a2a2a;"
        "border-radius: 4px; padding: 6px 10px; font-weight: bold;");
    m_qsyErrorBanner->setVisible(false);

    m_retryNoQsyBtn = new QPushButton("Skip QSY && Retry");
    m_retryNoQsyBtn->setStyleSheet(
        "background: " + patTheme::accent() + "; color: #000000; font-weight: bold;"
        "border: none; border-radius: 6px; padding: 6px 18px;");
    m_retryNoQsyBtn->setVisible(false);

    // ── Buttons ────────────────────────────────────────────────────────────────
    m_disconnectBtn = new QPushButton("Disconnect");
    m_closeBtn      = new QPushButton("Close");
    // Start with both disabled — Disconnect/Abort becomes available only
    // once Pat reports we are dialing or connected. Close becomes available
    // once the session has truly ended.
    m_disconnectBtn->setEnabled(false);
    m_closeBtn->setEnabled(false);

    // A button that cannot be used LOOKS unusable: grey, flat, dim text. (They
    // kept their colour when disabled: Abort stayed red with nothing to abort,
    // Close looked ready while the session was still running.)
    const QString off = "QPushButton:disabled { background: #1e1e1e; color: #5c5c5c; border: 1px dashed #3a3a3a; }";
    if (touchMode) {
        m_disconnectBtn->setStyleSheet(touchStyle::dangerButton + off);
        m_closeBtn->setStyleSheet(touchStyle::neutralButton + off);
    } else {
        m_disconnectBtn->setStyleSheet(
            "QPushButton { background: #c92a2a; color: white; border: 1px solid #c92a2a; border-radius: 4px; padding: 5px 16px; }"
            "QPushButton:pressed { background: #a51e1e; }" + off);
        m_closeBtn->setStyleSheet(
            "QPushButton { background: #333333; color: white; border: 1px solid #555555; border-radius: 4px; padding: 5px 16px; }"
            "QPushButton:pressed { background: #444444; }" + off);
    }
    m_disconnectBtn->setToolTip("Stops the session in progress. Greyed when there is nothing to stop.");
    m_closeBtn->setToolTip("Closes this window. Greyed while a session is running: stop it first.");

    // Retry: the same station again, without closing this window and going
    // back to the list. Shown only when an attempt ended WITHOUT connecting.
    m_retryBtn = new QPushButton("Retry");
    m_retryBtn->setVisible(false);
    m_retryBtn->setToolTip("Dial the same station again.");
    m_retryBtn->setStyleSheet(touchMode
        ? QString("QPushButton { background: " + patTheme::accent() + "; color: #1a1a1a; border: none; border-radius: 6px;"
                  " font-size: 15px; font-weight: bold; padding: 0 22px; min-height: 48px; }"
                  "QPushButton:pressed { background: #cc8400; }")
        : QString("QPushButton { background: " + patTheme::accent() + "; color: #1a1a1a; border: 1px solid " + patTheme::accent() + ";"
                  " border-radius: 4px; padding: 5px 18px; font-weight: bold; }"
                  "QPushButton:pressed { background: #cc8400; }"));

    auto *btnRow = new QHBoxLayout();
    btnRow->addWidget(m_retryNoQsyBtn);
    btnRow->addStretch();
    btnRow->addWidget(m_retryBtn);
    btnRow->addWidget(m_disconnectBtn);
    btnRow->addWidget(m_closeBtn);

    // ── Layout ─────────────────────────────────────────────────────────────────
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(10);
    layout->addLayout(statusRow);
    layout->addWidget(m_qsyErrorBanner);
    layout->addWidget(m_progressBar);
    layout->addWidget(m_console);
    layout->addLayout(btnRow);

    // Debounce timer for "session ended" — Pat sends transient dialing=false
    // status events between retry attempts, and we used to treat those as
    // session-ended (disabling the button mid-retry). Now we only declare
    // session-ended after a few seconds of no dialing AND no connection.
    m_endedDebounce = new QTimer(this);
    m_endedDebounce->setSingleShot(true);
    // 8 s: Pat itself waits 3 s after tuning before it reports "dialing" - with
    // 3 s here a status check in that gap declared the session ended before it began.
    m_endedDebounce->setInterval(8000);
    QObject::connect(m_endedDebounce, &QTimer::timeout,
                     this, &SessionConsole::onSessionTrulyEnded);

    QObject::connect(m_disconnectBtn, &QPushButton::clicked, this, &SessionConsole::onDisconnectClicked);
    QObject::connect(m_closeBtn,      &QPushButton::clicked, this, &QWidget::close);
    QObject::connect(m_retryNoQsyBtn, &QPushButton::clicked, this, [this]() {
        // Tell PAT to stop the current attempt (idempotent — no harm if
        // it already aborted on its own), then hand the URL back up to
        // ConnectView so it can strip ?freq= and reconnect.
        m_client->disconnect();
        m_disconnectSent = true;           // sent just above: leaving must not send it again over the new attempt
        setProperty("handedOver", true);   // the retry window takes over the session
        emit retryWithoutQsy(m_originalUrl);
        reject();  // close this session dialog; ConnectView opens a fresh one
    });
    QObject::connect(m_retryBtn, &QPushButton::clicked, this, [this]() {
        if (m_originalUrl.isEmpty() || !m_sessionEnded) return;
        m_retryBtn->setVisible(false);
        m_sessionEnded   = false;
        m_connected      = false;
        m_disconnectSent = false;
        m_failSeen       = false;
        m_cleanEnd       = false;
        if (m_endedDebounce) m_endedDebounce->stop();
        appendLog("--- Retry — " + QDateTime::currentDateTime().toString("hh:mm:ss") + " ---");
        m_statusLabel->setText("Connecting...");
        m_statusLabel->setStyleSheet("color: #fcc419; font-size: 11pt; font-weight: bold;");
        m_closeBtn->setEnabled(false);
        m_disconnectBtn->setText("Abort");
        m_disconnectBtn->setEnabled(true);
        emit retried();                    // the list knows a session is running again
        m_client->connect(m_originalUrl);
    });
    QObject::connect(m_client, &PatClient::wsEvent,    this, &SessionConsole::onWsEvent);
    QObject::connect(m_client, &PatClient::statusReady, this, [this](const QJsonObject &s) {
        updateStatus(s);
    });

    appendLog("Session started — " +
              QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss"));
}

void SessionConsole::onWsEvent(const QJsonObject &event)
{
    if (event.contains("LogLine"))
        appendLog(event.value("LogLine").toString().trimmed());

    if (event.contains("Progress"))
        updateProgress(event.value("Progress").toObject());

    if (event.contains("Status")) {
        // Parse WS status object and call updateStatus with normalized fields
        QJsonObject ws = event.value("Status").toObject();
        updateStatus(ws);
    }

    if (event.contains("Notification")) {
        QJsonObject n = event.value("Notification").toObject();
        appendLog("[!] " + n.value("title").toString() + " — " + n.value("body").toString());
    }

    // Pat ASKS something during the connect (a password, a channel that is
    // busy, the activation of the account, which messages to download) and
    // waits one to five minutes for the answer. With no answer the connect
    // fails. It used to be ignored here: nothing on screen, then a failure.
    if (event.contains("Prompt"))
        askPrompt(event.value("Prompt").toObject());
    if (event.contains("PromptAbort"))
        appendLog("[?] Pat no longer waits for the answer: "
                  + event.value("PromptAbort").toObject().value("message").toString());
}

void SessionConsole::askPrompt(const QJsonObject &prompt)
{
    const QString id   = prompt.value("id").toString();
    const QString kind = prompt.value("kind").toString();
    const QString text = prompt.value("message").toString();
    appendLog("[?] Pat asks: " + text);
    QString value;
    if (kind == "password") {
        bool ok = false;
        value = QInputDialog::getText(this, tr("Pat asks"), text + ":", QLineEdit::Password, QString(), &ok);
        if (!ok) { appendLog("[?] No password given - Pat will give up on this connect."); return; }
    } else if (kind == "busy-channel") {
        QMessageBox box(QMessageBox::Question, tr("Pat asks"),
                        text + tr("\n\nThe channel is busy. Connect anyway?"), QMessageBox::NoButton, this);
        QPushButton *go = box.addButton(tr("Connect anyway"), QMessageBox::AcceptRole);
        box.addButton(tr("Abort"), QMessageBox::RejectRole);
        box.exec();
        value = (box.clickedButton() == go) ? "continue" : "abort";
    } else if (kind == "pre-account-activation") {
        QMessageBox box(QMessageBox::Warning, tr("Winlink account not confirmed"),
            tr("Pat could not confirm that your Winlink account is active.\n\n"
               "If you continue, an over-the-air activation starts and you will receive a "
               "message with a NEW PASSWORD. That password is the only key to your account: "
               "if you lose it, it cannot be recovered.\n\n"
               "It is strongly recommended to create the account with Internet first.\n\nContinue?"),
            QMessageBox::NoButton, this);
        QPushButton *go = box.addButton(tr("Continue"), QMessageBox::AcceptRole);
        QPushButton *no = box.addButton(tr("Abort"), QMessageBox::RejectRole);
        box.setDefaultButton(no);
        box.exec();
        value = (box.clickedButton() == go) ? "confirmed" : "abort";
    } else if (kind == "account-activation") {
        QMessageBox box(QMessageBox::Warning, tr("New Winlink password"),
            tr("You are about to receive a computer-generated password for your new Winlink "
               "account. Once this message is downloaded, the password in it is the ONLY key "
               "to your account. If you lose it, it cannot be recovered.\n\n"
               "Are you ready to receive it and save it safely right now?"),
            QMessageBox::NoButton, this);
        QPushButton *yes = box.addButton(tr("Yes, receive it"), QMessageBox::AcceptRole);
        QPushButton *no  = box.addButton(tr("Not now"), QMessageBox::RejectRole);
        box.setDefaultButton(no);
        box.exec();
        value = (box.clickedButton() == yes) ? "accept" : "defer";
    } else if (kind == "multi-select") {
        // Which messages to download: a list with a tick per message.
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Pat asks"));
        auto *lay = new QVBoxLayout(&dlg);
        lay->addWidget(new QLabel(text + ":"));
        auto *list = new QListWidget(&dlg);
        for (const QJsonValue &v : prompt.value("options").toArray()) {
            const QJsonObject o = v.toObject();
            auto *it = new QListWidgetItem(o.value("desc").toString().isEmpty()
                ? o.value("value").toString()
                : o.value("desc").toString() + "  (" + o.value("value").toString() + ")", list);
            it->setData(Qt::UserRole, o.value("value").toString());
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(o.value("checked").toBool() ? Qt::Checked : Qt::Unchecked);
        }
        lay->addWidget(list, 1);
        auto *ok = new QPushButton(tr("Download the ticked messages"), &dlg);
        QObject::connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
        lay->addWidget(ok);
        dlg.resize(560, 420);
        dlg.exec();
        QStringList picked;
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->checkState() == Qt::Checked) picked << list->item(i)->data(Qt::UserRole).toString();
        value = picked.join(",");
    } else {
        appendLog("[?] This kind of question (" + kind + ") is not known to this version - not answered.");
        return;
    }
    m_client->sendPromptResponse(id, value);
    appendLog("[?] Answered.");
}

void SessionConsole::appendLog(const QString &line)
{
    if (line.isEmpty()) return;

    // A session that connected can still FAIL - the link drops in the middle
    // of the exchange ("Exchange failed: connection lost"). Pat says so in its
    // log; it is remembered so Retry is offered then too.
    {
        const QString low = line.toLower();
        if (low.contains("exchange failed") || low.contains("connection lost")
            || low.contains("unable to establish connection") || low.contains("connect failed")
            || low.contains("connection timed out") || low.contains("disconnected unexpectedly"))
            m_failSeen = true;
        // Pat's own word for a session that went to its normal end (after the
        // FF / FQ of the exchange). This, not the "connected" status, is what
        // says there is nothing to retry: the status can be missed on a short
        // session, and Retry then showed after a perfectly good one.
        if (low.endsWith("disconnected.")) m_cleanEnd = true;
    }

    // QSY-failure detection — if PAT's log stream shows a hamlib/rigctl
    // failure at any point AND we have the original connect URL AND the
    // URL has a ?freq= parameter to strip, expose the "Skip QSY & Retry"
    // button. One-shot: don't keep re-showing on repeated log lines.
    if (!m_qsyFailDetected
        && !m_originalUrl.isEmpty()
        && m_originalUrl.contains("freq=")) {
        const QString lower = line.toLower();
        const bool qsyErr =
               (lower.contains("hamlib") && (lower.contains("error")
                                          || lower.contains("fail")
                                          || lower.contains("refused")
                                          || lower.contains("cannot")
                                          || lower.contains("could not")
                                          || lower.contains("unable")))
            || lower.contains("unable to qsy")          // Pat's own wording for a CAT failure
            || lower.contains("unable to set frequency")
            || lower.contains("could not set frequency")
            || lower.contains("rigctl: error");
        if (qsyErr) {
            m_qsyFailDetected = true;
            m_qsyErrorBanner->setVisible(true);
            m_retryNoQsyBtn->setVisible(true);
        }
    }

    if (line == m_lastLine) {
        ++m_repeatCount;
        int dots = qMin(m_repeatCount * 2, 40);
        QString collapsed = line + " " + QString(dots, '.');
        if (m_repeatCount > 20) collapsed += QString(" (x%1)").arg(m_repeatCount + 1);

        QTextCursor cur = m_console->textCursor();
        cur.movePosition(QTextCursor::End);
        cur.select(QTextCursor::LineUnderCursor);
        cur.removeSelectedText();
        cur.insertText(collapsed);
    } else {
        m_console->appendPlainText(line);
        m_lastLine = line;
        m_repeatCount = 0;
    }
    // Force scroll to the bottom so the latest entry is always visible
    m_console->moveCursor(QTextCursor::End);
    QScrollBar *vbar = m_console->verticalScrollBar();
    vbar->setValue(vbar->maximum());
}

void SessionConsole::updateProgress(const QJsonObject &p)
{
    int total      = p.value("bytes_total").toInt();
    int transferred = p.value("bytes_transferred").toInt();
    QString mid    = p.value("mid").toString();
    QString subject = p.value("subject").toString();
    bool done      = p.value("done").toBool();
    bool receiving = p.value("receiving").toBool();
    bool sending   = p.value("sending").toBool();

    if (total > 0) {
        m_progressBar->show();
        m_progressBar->setMaximum(total);
        m_progressBar->setValue(transferred);
    }

    if (!mid.isEmpty()) {
        QString dir = receiving ? "↓" : sending ? "↑" : "";
        m_midLabel->setText(QString("%1 %2  %3").arg(dir, mid, subject));
    }

    if (done) {
        m_progressBar->setValue(total > 0 ? total : m_progressBar->maximum());
        appendLog(QString("✓ Transfer complete: %1").arg(subject));
    }
}

void SessionConsole::updateStatus(const QJsonObject &status)
{
    bool connected = status.value("connected").toBool();
    bool dialing   = status.value("dialing").toBool();
    QString remote = status.value("remote_addr").toString();

    // A session that was declared ended and then shows activity again was not
    // over: it is live again (and its real end will be seen).
    if ((dialing || connected) && m_sessionEnded) {
        m_sessionEnded = false;
        m_disconnectSent = false;
        if (m_retryBtn) m_retryBtn->setVisible(false);     // live again: nothing to retry
    }
    if (dialing) {
        // Active retry — cancel any pending "session ended" debounce.
        if (m_endedDebounce) m_endedDebounce->stop();
        m_statusLabel->setText("Dialing " + remote + "...");
        m_statusLabel->setStyleSheet("color: #fcc419; font-size: 11pt; font-weight: bold;");
        // During dialing the gentle /api/disconnect is unreliable (Pat
        // queues it, modem ignores until current retry finishes). Show
        // "Abort" so the operator knows clicking it stops the mode hard.
        m_disconnectBtn->setText("Abort");
        m_disconnectBtn->setEnabled(true);
        m_closeBtn->setEnabled(false);
    } else if (connected) {
        // Established — cancel any pending "session ended" debounce.
        if (m_endedDebounce) m_endedDebounce->stop();
        m_statusLabel->setText("Connected — " + remote);
        m_statusLabel->setStyleSheet("color: #51cf66; font-size: 11pt; font-weight: bold;");
        m_connected = true;
        m_disconnectBtn->setText("Disconnect");
        m_disconnectBtn->setEnabled(true);
        m_closeBtn->setEnabled(false);
    } else {
        // Both flags false: could be a brief gap between retries OR an
        // actual session end. Debounce — only declare ended after a few
        // sustained seconds of inactivity.
        if (m_endedDebounce && !m_endedDebounce->isActive() && !m_sessionEnded) {
            m_endedDebounce->start();
        }
    }
}

void SessionConsole::onSessionTrulyEnded()
{
    if (m_sessionEnded) return;
    m_sessionEnded = true;

    bool wasConnected = m_connected;
    m_statusLabel->setText("Session ended");
    m_statusLabel->setStyleSheet("color: #aaaaaa; font-size: 11pt; font-weight: bold;");
    m_disconnectBtn->setEnabled(false);
    m_closeBtn->setEnabled(true);
    m_progressBar->hide();
    appendLog("--- Session ended ---");
    m_connected = false;
    // It never connected, or it connected and the exchange failed (link
    // lost): offer the same station again, right here.
    const bool wentWell = m_cleanEnd && !m_failSeen;
    if (!wentWell && (!wasConnected || m_failSeen) && !m_originalUrl.isEmpty()) {
        m_retryBtn->setVisible(true);
        m_retryBtn->setFocus();
    }
    emit sessionDone(wasConnected);
}

void SessionConsole::onDisconnectClicked()
{
    // Abort (dialing) and Disconnect (connected) both end ONLY the current
    // connection attempt — they do NOT stop the mode. pat-http and the modem
    // keep running so the operator can pick another station and try again.
    //
    // VARA HF / Mercury sometimes ignore the very first /api/disconnect
    // because it arrives mid-handshake. Sending again ~2s later catches the
    // next opportunity and reliably ends the retry loop.
    bool isAbort = !m_connected;
    appendLog(isAbort ? "Aborting connection attempt..." : "Disconnecting...");
    m_disconnectBtn->setEnabled(false);

    m_client->disconnect();
    QTimer::singleShot(2000, this, [this]() {
        if (!m_sessionEnded) m_client->disconnect();
    });
    QTimer::singleShot(5000, this, [this]() {
        if (!m_sessionEnded) m_client->disconnect();
    });
}

void SessionConsole::closeEvent(QCloseEvent *event)
{
    // If the user closes the dialog (X / Esc / window manager) while a
    // session is still in progress, treat it as a graceful disconnect.
    // Pat keeps processing the disconnect in the background; the mode
    // (pat-http + modem) stays running so the operator can pick another
    // station and try again.
    if (!m_sessionEnded && !m_disconnectSent) {
        appendLog("Window closed — sending disconnect to Pat...");
        m_client->disconnect();
        m_disconnectSent = true;
    }
    QDialog::closeEvent(event);
}

void SessionConsole::done(int r)
{
    // Esc does not go through the close event (Qt 6.3 and later): the window
    // went away while the radio kept calling, with no Abort left on screen.
    // Leaving this window - by ANY way - ends the call.
    if (!m_sessionEnded && !m_disconnectSent) {
        m_client->disconnect();
        m_disconnectSent = true;
    }
    QDialog::done(r);
}
