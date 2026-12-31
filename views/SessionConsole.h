//
// Author  : Sylvain Deguire (VA2OPS)
// Date    : May 2026
// Purpose : Session console — shows live protocol exchange during Winlink connect
//

#pragma once

#include <QDialog>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QLabel>
#include <QPushButton>
#include <QJsonObject>
#include <QTimer>
#include "../PatClient.h"

class SessionConsole : public QDialog
{
    Q_OBJECT

public:
    explicit SessionConsole(PatClient *client, bool touchMode, QWidget *parent = nullptr);

    // Called by the caller (ConnectView) right after starting a session so
    // the console can offer a "Retry without QSY" fallback if PAT's log
    // stream shows a hamlib/rigctl failure.
    void setConnectUrl(const QString &url) { m_originalUrl = url; }

public slots:
    void onWsEvent(const QJsonObject &event);

signals:
    void sessionDone(bool wasConnected);
    // Fired when the operator clicks "Skip QSY & Retry" after a hamlib
    // failure — payload is the ORIGINAL connect URL (still with ?freq=).
    // Caller is expected to strip the freq/bw params and reconnect.
    void retryWithoutQsy(const QString &originalUrl);
    // The operator pressed Retry after an attempt that did not connect: the
    // same station is being dialled again, in this same window.
    void retried();

public slots:
    void done(int r) override;          // EVERY way out (Esc, X, Close) ends the call - not only the close event

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void onDisconnectClicked();
    void onSessionTrulyEnded();

private:
    void appendLog(const QString &line);
    void updateProgress(const QJsonObject &progress);
    void updateStatus(const QJsonObject &status);

    PatClient      *m_client;
    bool            m_touchMode;

    QLabel         *m_statusLabel;
    QLabel         *m_midLabel;
    QProgressBar   *m_progressBar;
    QPlainTextEdit *m_console;
    QPushButton    *m_disconnectBtn;
    QPushButton    *m_closeBtn;
    QPushButton    *m_retryNoQsyBtn;    // hidden until hamlib failure detected
    QPushButton    *m_retryBtn = nullptr;   // shown when a session ended WITHOUT finishing its exchange
    bool            m_failSeen = false;     // Pat's log said the dial or the exchange failed
    bool            m_cleanEnd = false;     // Pat's log said "Disconnected.": the exchange went to its normal end
    QLabel         *m_qsyErrorBanner;   // red bar shown alongside the retry btn

    bool            m_connected = false;
    bool            m_sessionEnded = false;
    bool            m_qsyFailDetected = false; // one-shot to avoid re-showing
    bool            m_disconnectSent = false;  // the closing disconnect was sent (once)
    void            askPrompt(const QJsonObject &prompt);   // a question from Pat during the connect
    QTimer         *m_endedDebounce = nullptr;
    QString         m_lastLine;
    QString         m_originalUrl;       // set via setConnectUrl()
    int             m_repeatCount = 0;
};
