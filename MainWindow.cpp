//
// Author  : Sylvain Deguire (VA2OPS)
// Date    : May 2026
// Purpose : QtPatWinlink main window — Desktop and Touch UI
//

#include "Theme.h"
#include "MainWindow.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QWidget>
#include <QApplication>
#include <QScreen>
#include <QTimer>
#include <QMessageBox>
#include <QStatusBar>
#include <QLocalSocket>
#include <QJsonDocument>
#include <QProcess>
#include <QUrl>
#include <QUrlQuery>
#include <unistd.h>
#include "views/FormPickerDialog.h"
#include "views/FormRenderDialog.h"
#include "views/PositionReportDialog.h"
#include "views/P2PListenDialog.h"
#include "views/PeerConnectDialog.h"
#include "views/SessionConsole.h"

MainWindow::MainWindow(const QString &patUrl, bool touchMode,
                       const QString &band, const QString &modem,
                       bool mailViewer, QWidget *parent)
    : QMainWindow(parent)
    , m_client(new PatClient(patUrl, this))
    , m_touchMode(touchMode)
    , m_mailViewer(mailViewer)
    , m_band(band)
    , m_modem(modem)
{
    setWindowTitle(mailViewer ? "Mail Viewer — LiaisonOS" : "Pat Winlink — LiaisonOS");

    if (touchMode)
        setWindowFlags(Qt::Window | Qt::FramelessWindowHint);

    m_inbox   = new InboxView(m_client, m_touchMode, this);
    m_outbox  = new OutboxView(m_client, m_touchMode, this);
    m_sent    = new SentView(m_client, m_touchMode, this);
    m_archive = new ArchiveView(m_client, m_touchMode, this);
    m_compose = new ComposeView(m_client, m_touchMode, m_modem, this);
    m_connect = new ConnectView(m_client, m_touchMode, this);
    m_actionMenu = new ActionMenu(m_touchMode, this, m_mailViewer);

    buildUI();

    QObject::connect(m_client, &PatClient::statusReady, this, &MainWindow::onStatusReady);
    QObject::connect(m_client, &PatClient::wsEvent,     this, &MainWindow::onWsEvent);

    // Navigate to compose from inbox (reply/new)
    QObject::connect(m_inbox,  &InboxView::composeRequested,   this, &MainWindow::showCompose);
    QObject::connect(m_outbox, &OutboxView::composeRequested,  this, &MainWindow::showCompose);
    QObject::connect(m_sent,   &SentView::composeRequested,    this, &MainWindow::showCompose);
    QObject::connect(m_archive,&ArchiveView::composeRequested, this, &MainWindow::showCompose);
    QObject::connect(m_actionMenu, &ActionMenu::composeRequested, this, [this]() { showCompose(); });
    // In mail-viewer mode, the Connect action is a no-op — there's no VARA
    // /modem chain running (we're alongside a presence mode like JS8/VarAC),
    // so dialing would just fail. Operator uses this window strictly for
    // reading / composing / archiving.
    // Outside a mode (Mail Viewer) the same entry reads "RMS List": the station
    // list is shown to be looked at and managed - filters, fresh download,
    // favourites, manual stations - with NO connect and no radio command.
    QObject::connect(m_actionMenu, &ActionMenu::connectRequested, this, &MainWindow::showConnect);
    QObject::connect(m_actionMenu, &ActionMenu::closeRequested,   this, &QWidget::close);
    QObject::connect(m_actionMenu, &ActionMenu::openInBrowserRequested,
                     this, &MainWindow::handoffToBrowser);
    QObject::connect(m_actionMenu, &ActionMenu::positionRequested, this, [this]() {
        auto *dlg = new PositionReportDialog(m_client, m_touchMode, this);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(dlg, &PositionReportDialog::sent, this, [this]() {
            setStatusActivity("●  Position report queued to outbox");
            QTimer::singleShot(3000, this, [this]() { setStatusIdle("●  Idle"); });
        });
        dlg->show();
    });
    QObject::connect(m_actionMenu, &ActionMenu::formsUpdateRequested, this, [this]() {
        setStatusActivity("●  Updating form templates...");
        m_client->updateFormTemplates();
    });
    QObject::connect(m_actionMenu, &ActionMenu::p2pListenRequested, this, [this]() {
        auto *dlg = new P2PListenDialog(m_client, m_touchMode, m_modem, this);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->show();
    });
    // In mail-viewer mode there's no modem chain running, same as the
    // Connect-to-RMS branch above — a peer connect would just fail.
    if (!m_mailViewer) {
        QObject::connect(m_actionMenu, &ActionMenu::p2pConnectRequested, this, [this]() {
            PeerConnectDialog dlg(m_modem, m_touchMode, this);
            if (dlg.exec() != QDialog::Accepted) return;
            QString url = dlg.connectUrl();
            if (url.isEmpty()) return;
            m_client->connect(url);
            auto *console = new SessionConsole(m_client, m_touchMode, this);
            console->setAttribute(Qt::WA_DeleteOnClose);
            console->setConnectUrl(url);
            console->show();
        });
    }
    QObject::connect(m_client, &PatClient::formTemplatesUpdateFailed, this, [this](const QString &why) {
        setStatusIdle("●  Form templates NOT updated", "#ff6b6b");
        QMessageBox::warning(this, "Form templates not updated",
            "The form templates could not be updated (this needs Internet):\n\n" + why +
            "\n\nThe templates already on this station are unchanged.");
        setStatusIdle("●  Idle");
    });
    QObject::connect(m_client, &PatClient::formTemplatesUpdated, this, [this]() {
        setStatusActivity("●  Form templates updated");
        QTimer::singleShot(3000, this, [this]() { setStatusIdle("●  Idle"); });
    });
    QObject::connect(m_actionMenu, &ActionMenu::aboutRequested,   this, [this]() {
        QMessageBox::about(this, "About QtPatWinlink",
            "<h2>QtPatWinlink</h2>"
            "<p>Native Qt client for Pat Winlink — replaces the browser-based "
            "Pat web UI with a touch-friendly application built for emergency "
            "communications in the field.</p>"
            "<p><b>OS:</b> LiaisonOS<br>"
            "<b>Author:</b> Sylvain Deguire — VA2OPS</p>"
            "<p>© 2026</p>");
    });

    // Compose done → back to inbox
    QObject::connect(m_compose, &ComposeView::done, this, &MainWindow::showInbox);
    QObject::connect(m_connect, &ConnectView::done, this, &MainWindow::showInbox);

    // Whenever a message gets posted, refresh the outbox so it's current
    // whenever the user navigates there.
    QObject::connect(m_client, &PatClient::messagePosted, this, [this]() {
        m_outbox->refresh();
    });

    // "Use Template" → open form picker → render dialog → fetch submitted data → prefill composer
    QObject::connect(m_compose, &ComposeView::templateRequested, this, [this]() {
        auto *picker = new FormPickerDialog(m_client, m_touchMode, this);
        picker->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(picker, &FormPickerDialog::formSelected, this,
            [this](const QString &templatePath) {
                auto *render = new FormRenderDialog(m_client, templatePath, m_touchMode, this);
                render->setAttribute(Qt::WA_DeleteOnClose);
                QObject::connect(render, &FormRenderDialog::formSubmitted, this,
                    [this, render](const QString &) {
                        render->setProperty("submitted", true);
                        setStatusActivity("●  Form submitted — importing into composer...");
                        m_client->fetchFormData();
                    });
                // A form that is closed WITHOUT being submitted leaves nothing
                // behind: its key is removed, or every later Send is refused.
                QObject::connect(render, &QDialog::finished, this, [this, render](int) {
                    if (!render->property("submitted").toBool())
                        m_client->clearFormInstanceCookie();
                });
                render->show();
            });
        picker->show();
    });

    QObject::connect(m_client, &PatClient::formDataReady, this,
        [this](const QString &to, const QString &cc,
               const QString &subject, const QString &body) {
            QString fullTo = to;
            if (!cc.isEmpty()) {
                if (!fullTo.isEmpty()) fullTo += " ";
                fullTo += cc;
            }
            m_compose->prefill(fullTo, subject, body);
            setStatusActivity("●  Form data imported into composer");
            QTimer::singleShot(3000, this, [this]() { setStatusIdle("●  Idle"); });
        });

    if (!band.isEmpty() || !modem.isEmpty())
        m_connect->setDefaultFilters(band, modem);
    if (m_mailViewer) m_connect->setListOnly(true);

    m_client->connectWebSocket();

    // Poll status every 5 seconds
    auto *timer = new QTimer(this);
    QObject::connect(timer, &QTimer::timeout, m_client, &PatClient::fetchStatus);
    timer->start(5000);

    // Debounced mailbox-changed handler. Pat's fsnotify emits an
    // UpdateMailbox event per file write; a Winlink transfer with 10
    // messages generates ~30 events over a few seconds. Without a
    // debounce, each event fires a fetch on all 4 views (or even one)
    // and hammers Pat's HTTP threadpool, starving /api/connect and
    // making the app look frozen. Instead: (re)start an 800ms timer
    // on every UpdateMailbox, and when it finally fires (silence),
    // refresh ONLY the currently-visible mailbox view. Single fetch,
    // still feels instant, no burst.
    m_refreshDebounce = new QTimer(this);
    m_refreshDebounce->setSingleShot(true);
    m_refreshDebounce->setInterval(800);
    QObject::connect(m_client, &PatClient::mailboxUpdated, m_refreshDebounce,
                     QOverload<>::of(&QTimer::start));
    QObject::connect(m_refreshDebounce, &QTimer::timeout, this, [this]() {
        QWidget *cur = m_stack->currentWidget();
        if      (cur == m_inbox)   m_inbox->refresh();
        else if (cur == m_outbox)  m_outbox->refresh();
        else if (cur == m_sent)    m_sent->refresh();
        else if (cur == m_archive) m_archive->refresh();
        // Compose / Connect not currently visible → skip
    });

    showInbox();
}

void MainWindow::buildUI()
{
    int tabHeight  = m_touchMode ? 72 : 36;
    int fontSize   = m_touchMode ? 16 : 11;

    QString tabStyle = QString(
        "QPushButton {"
        "  border: none;"
        "  border-bottom: 3px solid transparent;"
        "  padding: 4px 16px;"
        "  font-size: %1pt;"
        "  color: #cccccc;"
        "  background: #1e1e1e;"
        "}"
        "QPushButton:hover { color: #ffffff; }"
        "QPushButton[active=true] {"
        "  border-bottom: 3px solid " + patTheme::accent() + ";"
        "  color: #ffffff;"
        "}"
    ).arg(fontSize);

    m_btnInbox   = new QPushButton("Inbox");
    m_btnOutbox  = new QPushButton("Outbox");
    m_btnSent    = new QPushButton("Sent");
    m_btnArchive = new QPushButton("Archive");
    m_btnAction  = new QPushButton("Action ▾");

    for (auto *btn : {m_btnInbox, m_btnOutbox, m_btnSent, m_btnArchive, m_btnAction}) {
        btn->setStyleSheet(tabStyle);
        btn->setFixedHeight(tabHeight);
        btn->setCheckable(false);
    }

    m_statusLabel = new QLabel("●  Idle");
    setStatusIdle("●  Idle");

    statusBar()->setSizeGripEnabled(false);
    statusBar()->setStyleSheet(
        "QStatusBar { background: #1a1a1a; border-top: 1px solid #2a2a2a; }"
        "QStatusBar::item { border: none; }"
    );
    if (m_touchMode) statusBar()->setMinimumHeight(40);
    statusBar()->addWidget(m_statusLabel, 1);

    auto *topBar = new QHBoxLayout();
    topBar->setContentsMargins(0, 0, 0, 0);
    topBar->setSpacing(0);
    topBar->addWidget(m_btnAction);
    topBar->addWidget(m_btnInbox);
    topBar->addWidget(m_btnOutbox);
    topBar->addWidget(m_btnSent);
    topBar->addWidget(m_btnArchive);
    topBar->addStretch();

    if (m_touchMode) {
        auto *minBtn   = new QPushButton("—");
        auto *closeBtn = new QPushButton("✕");

        QString winBtnBase = QString(
            "QPushButton { background: #1e1e1e; color: #cccccc; border: none;"
            "  font-size: %1pt; min-width: %2px; }"
        ).arg(fontSize).arg(tabHeight);

        minBtn->setStyleSheet(winBtnBase +
            "QPushButton:hover { background: #2a2a2a; color: #ffffff; }");
        closeBtn->setStyleSheet(winBtnBase +
            "QPushButton:hover { background: #c92a2a; color: #ffffff; }");

        minBtn->setFixedHeight(tabHeight);
        closeBtn->setFixedHeight(tabHeight);

        topBar->addWidget(minBtn);
        topBar->addWidget(closeBtn);

        QObject::connect(minBtn,   &QPushButton::clicked, this, &QWidget::showMinimized);
        QObject::connect(closeBtn, &QPushButton::clicked, this, &QWidget::close);
    }

    auto *topWidget = new QWidget();
    topWidget->setStyleSheet("background: #1e1e1e;");
    topWidget->setLayout(topBar);

    m_stack = new QStackedWidget();
    m_stack->addWidget(m_inbox);
    m_stack->addWidget(m_outbox);
    m_stack->addWidget(m_sent);
    m_stack->addWidget(m_archive);
    m_stack->addWidget(m_compose);
    m_stack->addWidget(m_connect);

    auto *mainLayout = new QVBoxLayout();
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);
    mainLayout->addWidget(topWidget);
    mainLayout->addWidget(m_stack);

    auto *central = new QWidget();
    central->setLayout(mainLayout);
    central->setStyleSheet("background: #121212;");
    setCentralWidget(central);

    QObject::connect(m_btnInbox,   &QPushButton::clicked, this, &MainWindow::showInbox);
    QObject::connect(m_btnOutbox,  &QPushButton::clicked, this, &MainWindow::showOutbox);
    QObject::connect(m_btnSent,    &QPushButton::clicked, this, &MainWindow::showSent);
    QObject::connect(m_btnArchive, &QPushButton::clicked, this, &MainWindow::showArchive);
    QObject::connect(m_btnAction,  &QPushButton::clicked, this, [this]() {
        if (m_touchMode)
            m_actionMenu->setMinimumWidth(QApplication::primaryScreen()->geometry().width() / 3);
        m_actionMenu->popup(m_btnAction->mapToGlobal(m_btnAction->rect().bottomLeft()));
    });

    resize(m_touchMode ? 1024 : 900, m_touchMode ? 600 : 650);
}

void MainWindow::setActiveTab(QPushButton *btn)
{
    for (auto *b : {m_btnInbox, m_btnOutbox, m_btnSent, m_btnArchive, m_btnAction}) {
        b->setProperty("active", b == btn);
        b->style()->unpolish(b);
        b->style()->polish(b);
    }
}

void MainWindow::showInbox()
{
    setActiveTab(m_btnInbox);
    m_stack->setCurrentWidget(m_inbox);
    m_inbox->refresh();
}

void MainWindow::showOutbox()
{
    setActiveTab(m_btnOutbox);
    m_stack->setCurrentWidget(m_outbox);
    m_outbox->refresh();
}

void MainWindow::showSent()
{
    setActiveTab(m_btnSent);
    m_stack->setCurrentWidget(m_sent);
    m_sent->refresh();
}

void MainWindow::showArchive()
{
    setActiveTab(m_btnArchive);
    m_stack->setCurrentWidget(m_archive);
    m_archive->refresh();
}

void MainWindow::showCompose(const QString &to, const QString &subject, const QString &body)
{
    setActiveTab(nullptr);
    m_compose->prefill(to, subject, body);
    // Ask Pat for current listen state so the P2P Only checkbox default
    // matches "am I in P2P listen mode right now?" — catches the case
    // where operator just toggled listen mode in the P2P Listen dialog.
    m_compose->refreshP2PDefault();
    m_stack->setCurrentWidget(m_compose);
}

void MainWindow::showConnect()
{
    setActiveTab(nullptr);
    m_stack->setCurrentWidget(m_connect);
    m_connect->refresh();
}

void MainWindow::onStatusReady(const QJsonObject &status)
{
    bool connected = status.value("connected").toBool();
    setStatusIdle(QString("●  ") + (connected ? "Connected" : "Idle"),
                  connected ? "#51cf66" : "#888888");
}

void MainWindow::setStatusIdle(const QString &text, const QString &color)
{
    m_statusLabel->setStyleSheet(QString("color: %1; font-size: 11pt; padding: 0 10px;").arg(color));
    m_statusLabel->setText(text);
}

void MainWindow::setStatusActivity(const QString &text)
{
    m_statusLabel->setStyleSheet("color: " + patTheme::accent() + "; font-size: 12pt; font-weight: bold; padding: 0 10px;");
    m_statusLabel->setText(text);
}

void MainWindow::onWsEvent(const QJsonObject &event)
{
    QString type = event.value("type").toString();
    if (type == "newMessage") {
        // Refresh whichever mailbox is currently shown
        auto *current = m_stack->currentWidget();
        if (current == m_inbox)   m_inbox->refresh();
        if (current == m_outbox)  m_outbox->refresh();
        if (current == m_sent)    m_sent->refresh();
        if (current == m_archive) m_archive->refresh();
    }
}

// ── Safety-net: hand off to the Min web browser ──────────────────────────────
// Action menu → Open in Browser. Confirms, tells et-supervisor not to cascade
// when QtPatWinlink exits, launches the browser at Pat's web UI, then closes
// this app. The mode (pat-http + modem) keeps running.

void MainWindow::handoffToBrowser()
{
    if (m_mailViewer) {
        // Mail Viewer: Pat was started BY this window and stops with it. The
        // browser is opened and this window STAYS, so the page keeps working.
        // (It closed half a second later and the browser showed "connection refused".)
        if (!launchBrowser(m_client->baseUrl() + "/ui")) {
            QMessageBox::critical(this, "Open in Browser", "Could not launch any browser.");
            return;
        }
        setStatusActivity("●  Pat opened in the browser — keep this window open while you use it");
        return;
    }
    auto reply = QMessageBox::question(this,
        "Open in Browser",
        "Switch from QtPatWinlink to the Pat web UI in your browser?\n\n"
        "QtPatWinlink will close. The Winlink mode keeps running, and the "
        "browser will connect to Pat at http://localhost:8080/ui.\n\n"
        "Use this as a safety net if QtPatWinlink misbehaves.",
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (reply != QMessageBox::Yes) return;

    // Build the URL with current mode/band so Pat opens the right view.
    QUrl url(m_client->baseUrl() + "/ui");
    QUrlQuery q;
    if (!m_modem.isEmpty()) q.addQueryItem("mode", m_modem);
    if (!m_band.isEmpty())  q.addQueryItem("band", m_band);
    if (q.hasQueryItem("mode") || q.hasQueryItem("band")) url.setQuery(q);

    // Tell the supervisor not to cascade when we exit.
    if (!notifySupervisorIgnoreExit()) {
        QMessageBox::warning(this, "Open in Browser",
            "li-supervisor did not confirm the hand-off (not reachable, or it does "
            "not run this window).\n\n"
            "Closing QtPatWinlink right now would also stop the Winlink mode. "
            "Aborting the browser hand-off — use the dashboard's Stop button "
            "if you want to end the mode.");
        return;
    }

    // Launch the browser.
    if (!launchBrowser(url.toString())) {
        QMessageBox::critical(this, "Open in Browser",
            "Could not launch any browser. Aborting.");
        // We've already set ignore_exit on the supervisor side, but staying
        // open is fine — ignore_exit only kicks in on our NEXT exit.
        return;
    }

    // Give the browser a moment to map its window before we vanish.
    QTimer::singleShot(500, this, &QWidget::close);
}

bool MainWindow::notifySupervisorIgnoreExit()
{
    const QString sockPath =
        QString("/run/user/%1/li-supervisor.sock").arg(getuid());

    QLocalSocket sock;
    sock.connectToServer(sockPath);
    if (!sock.waitForConnected(1500)) return false;

    QJsonObject cmd;
    cmd["cmd"]     = "ignore-exit";
    cmd["process"] = "qtpatwinlink";
    sock.write(QJsonDocument(cmd).toJson(QJsonDocument::Compact) + "\n");
    sock.waitForBytesWritten(1500);

    // Best-effort read of the response — we don't strictly need it but
    // waiting for ack ensures the supervisor has set the flag before we
    // start the browser launch / exit sequence.
    // The answer is READ: "not found" means the supervisor will still stop the
    // mode when this window closes, so the hand-off must not go on.
    if (!sock.waitForReadyRead(2000)) { sock.disconnectFromServer(); return false; }
    const QJsonObject ans = QJsonDocument::fromJson(sock.readAll().trimmed()).object();
    sock.disconnectFromServer();
    return ans.value("status").toString() == QLatin1String("ok");
}

bool MainWindow::launchBrowser(const QString &url)
{
    // Same priority chain as et-supervisor's _open_browser.
    const QStringList browsers = {"min", "firefox-esr", "firefox", "xdg-open"};
    for (const QString &b : browsers) {
        if (QProcess::startDetached(b, {url})) return true;
    }
    return false;
}

void MainWindow::setListModem(const QString &name)
{
    if (m_connect && !name.isEmpty()) m_connect->setDefaultFilters(m_band, name.toLower());
}
