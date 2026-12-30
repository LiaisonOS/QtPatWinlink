//
// Author  : Sylvain Deguire (VA2OPS)
// Date    : May 2026
// Purpose : Message viewer dialog with action toolbar
//

#include "Theme.h"
#include "MessageDialog.h"
#include "LongPressFilter.h"
#include "../TouchStyle.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QLabel>
#include <QTextEdit>
#include <QPushButton>
#include <QFrame>
#include <QToolBar>
#include <QAction>
#include <QJsonObject>
#include <QJsonArray>
#include <QMessageBox>
#include <QScroller>
#include <QMenu>
#include <QTextCursor>
#include <QApplication>
#include <QScreen>
#include <QClipboard>
#include <QTimer>
#include <QDir>
#include <QFileDialog>

static QString btnStyle(const QString &bg, const QString &hover, bool touch,
                        const QString &textColor = "#e0e0e0", bool bold = false)
{
    int radius = touch ? 6 : 4;
    int padV   = touch ? 0 : 5;
    int padH   = touch ? 22 : 14;
    int fontPx = touch ? 18 : 10;
    QString minH = touch ? "min-height: 58px;" : "";
    QString weight = bold ? "font-weight: bold;" : "";
    return QString(
        "QPushButton { background: %1; color: %3; border: none;"
        "  border-radius: %4px; padding: %5px %6px; font-size: %7%8; %9 %10 }"
        "QPushButton:hover { background: %2; }"
    ).arg(bg, hover, textColor)
     .arg(radius).arg(padV).arg(padH).arg(fontPx).arg(touch ? "px" : "pt").arg(minH, weight);
}

MessageDialog::MessageDialog(const QJsonObject &message, const QString &box,
                             PatClient *client, bool touchMode, QWidget *parent)
    : QDialog(parent)
{
    QString subject = message.value("Subject").toString();
    QString from    = message.value("From").toObject().value("Addr").toString();
    QString mid     = message.value("MID").toString();

    QString toList;
    for (const auto &t : message.value("To").toArray())
        toList += t.toObject().value("Addr").toString() + " ";
    toList = toList.trimmed();
    QString ccList;
    for (const auto &t : message.value("Cc").toArray())
        ccList += t.toObject().value("Addr").toString() + " ";
    ccList = ccList.trimmed();
    // The files that came with the message: name and size.
    QList<QPair<QString, int>> files;
    for (const auto &f : message.value("Files").toArray())
        files.append({f.toObject().value("Name").toString(), f.toObject().value("Size").toInt()});

    QString body = message.value("Body").toString();

    setWindowTitle("Message — " + subject);
    setMinimumSize(700, 520);

    int labelPt   = touchMode ? 13 : 10;
    int hkeyPt    = touchMode ? 13 : 10;
    int bodyPt    = touchMode ? 13 : 10;

    setStyleSheet(QString(
        "QDialog { background: #121212; color: #e0e0e0; }"
        "QLabel  { color: #e0e0e0; font-size: %1pt; }"
        "QLabel#hkey { color: #888888; font-weight: bold; font-size: %2pt; }"
        "QTextEdit { background: #1e1e1e; color: #e0e0e0; border: 1px solid #2a2a2a;"
        "            border-radius: 6px; font-size: %3pt; padding: 6px; }"
        "QFrame#sep { color: #2a2a2a; }"
    ).arg(labelPt).arg(hkeyPt).arg(bodyPt));

    // ── Toolbar ───────────────────────────────────────────────────────────────
    auto *toolbar = new QWidget();
    toolbar->setStyleSheet("background: #1a1a1a; border-bottom: 1px solid #2a2a2a;");

    auto *btnReply    = new QPushButton("Reply");
    auto *btnReplyAll = new QPushButton("Reply All");
    auto *btnForward  = new QPushButton("Forward");
    auto *btnEditNew  = new QPushButton("Edit as New");
    QPushButton *btnCopy = touchMode ? new QPushButton("Copy") : nullptr;
    auto *btnArchive  = new QPushButton("Archive");
    auto *btnDelete   = new QPushButton("Delete");
    auto *btnClose    = new QPushButton("Close");

    btnReply->setStyleSheet(btnStyle(patTheme::accent(), patTheme::accent(), touchMode, "#000000", true));
    btnReplyAll->setStyleSheet(btnStyle(patTheme::accent(), patTheme::accent(), touchMode, "#000000", true));
    btnForward->setStyleSheet(btnStyle("#333333", "#444444", touchMode));
    btnEditNew->setStyleSheet(btnStyle("#333333", "#444444", touchMode));
    if (btnCopy) btnCopy->setStyleSheet(btnStyle("#333333", "#444444", touchMode));
    btnArchive->setStyleSheet(btnStyle("#333333", "#444444", touchMode));
    btnDelete->setStyleSheet(btnStyle("#c92a2a", "#e03131", touchMode));
    btnClose->setStyleSheet(btnStyle("#2a2a2a", "#3a3a3a", touchMode));

    auto *tbLayout = new QHBoxLayout(toolbar);
    tbLayout->setContentsMargins(8, 6, 8, 6);
    tbLayout->setSpacing(6);
    tbLayout->addWidget(btnReply);
    tbLayout->addWidget(btnReplyAll);
    tbLayout->addWidget(btnForward);
    tbLayout->addWidget(btnEditNew);
    if (btnCopy) tbLayout->addWidget(btnCopy);
    tbLayout->addSpacing(16);
    tbLayout->addWidget(btnArchive);
    tbLayout->addWidget(btnDelete);
    tbLayout->addStretch();
    tbLayout->addWidget(btnClose);

    // ── Header ────────────────────────────────────────────────────────────────
    auto *fromKey    = new QLabel("From:");    fromKey->setObjectName("hkey");
    auto *toKey      = new QLabel("To:");      toKey->setObjectName("hkey");
    auto *subjectKey = new QLabel("Subject:"); subjectKey->setObjectName("hkey");
    auto *dateKey    = new QLabel("Date:");    dateKey->setObjectName("hkey");

    auto *fromVal    = new QLabel(from);
    auto *toVal      = new QLabel(toList);
    auto *subjectVal = new QLabel(subject);
    auto *dateVal    = new QLabel(message.value("Date").toString().left(19).replace("T", " "));

    auto *header = new QGridLayout();
    header->setColumnStretch(1, 1);
    header->setSpacing(6);
    header->setContentsMargins(0, 0, 0, 0);
    header->addWidget(fromKey,    0, 0); header->addWidget(fromVal,    0, 1);
    header->addWidget(toKey,      1, 0); header->addWidget(toVal,      1, 1);
    header->addWidget(subjectKey, 2, 0); header->addWidget(subjectVal, 2, 1);
    header->addWidget(dateKey,    3, 0); header->addWidget(dateVal,    3, 1);
    int hrow = 4;
    if (!ccList.isEmpty()) {
        auto *ccKey = new QLabel("Cc:"); ccKey->setObjectName("hkey");
        auto *ccVal = new QLabel(ccList); ccVal->setWordWrap(true);
        header->addWidget(ccKey, hrow, 0); header->addWidget(ccVal, hrow, 1); ++hrow;
    }
    // Attached files: each one is named and can be saved. (They were never
    // shown at all - a message with a photo looked like plain text.)
    QLabel *fileStatus = nullptr;
    if (!files.isEmpty()) {
        auto *fKey = new QLabel("Files:"); fKey->setObjectName("hkey");
        auto *fBox = new QWidget(); auto *fLay = new QVBoxLayout(fBox);
        fLay->setContentsMargins(0, 0, 0, 0); fLay->setSpacing(4);
        fileStatus = new QLabel(); fileStatus->setWordWrap(true); fileStatus->setVisible(false);
        for (const auto &f : files) {
            const QString fname = f.first;
            auto *b = new QPushButton(QString::fromUtf8("\xF0\x9F\x93\x8E  %1   (%2 KB)  \xE2\x80\x94 save")
                                          .arg(fname).arg(f.second / 1024.0, 0, 'f', 1));
            b->setStyleSheet(btnStyle("#333333", "#444444", touchMode));
            QObject::connect(b, &QPushButton::clicked, this, [this, client, box, mid, fname, fileStatus]() {
                const QString dir = QDir::homePath() + "/Downloads";
                QDir().mkpath(dir);
                const QString dest = QFileDialog::getSaveFileName(this, tr("Save attached file"), dir + "/" + fname);
                if (dest.isEmpty()) return;
                fileStatus->setText(tr("Saving %1 ...").arg(fname)); fileStatus->setVisible(true);
                client->saveAttachment(box, mid, fname, dest);
            });
            fLay->addWidget(b, 0, Qt::AlignLeft);
        }
        fLay->addWidget(fileStatus);
        header->addWidget(fKey, hrow, 0, Qt::AlignTop); header->addWidget(fBox, hrow, 1); ++hrow;
        QObject::connect(client, &PatClient::attachmentSaved, this, [fileStatus](const QString &name, const QString &dest) {
            fileStatus->setStyleSheet("color:#51cf66;");
            fileStatus->setText(tr("Saved %1 to %2").arg(name, dest)); fileStatus->setVisible(true);
        });
        QObject::connect(client, &PatClient::attachmentFailed, this, [fileStatus](const QString &name, const QString &why) {
            fileStatus->setStyleSheet("color:#ff8080;font-weight:bold;");
            fileStatus->setText(tr("%1 could NOT be saved: %2").arg(name, why)); fileStatus->setVisible(true);
        });
    }

    auto *sep = new QFrame();
    sep->setObjectName("sep");
    sep->setFrameShape(QFrame::HLine);

    // ── Body ──────────────────────────────────────────────────────────────────
    auto *bodyEdit = new QTextEdit();
    bodyEdit->setReadOnly(true);
    bodyEdit->setPlainText(body);
    bodyEdit->setFont(QFont("Monospace", touchMode ? 12 : 10));

    if (touchMode) {
        bodyEdit->setTextInteractionFlags(Qt::NoTextInteraction);
        QScroller::grabGesture(bodyEdit->viewport(), QScroller::LeftMouseButtonGesture);

        auto *lp = new LongPressFilter(bodyEdit->viewport());
        QObject::connect(lp, &LongPressFilter::longPressed, this,
            [this, bodyEdit](const QPoint &pos) {
                bodyEdit->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                                  Qt::TextSelectableByKeyboard);
                QTextCursor cur = bodyEdit->cursorForPosition(pos);
                cur.select(QTextCursor::WordUnderCursor);
                bodyEdit->setTextCursor(cur);

                auto *menu = new QMenu(this);
                menu->setAttribute(Qt::WA_DeleteOnClose);
                menu->setStyleSheet(touchStyle::menuStyle);

                QAction *copyAct   = menu->addAction("Copy");
                QAction *selAllAct = menu->addAction("Select All");

                QObject::connect(copyAct, &QAction::triggered, bodyEdit, [bodyEdit]() {
                    bodyEdit->copy();
                    bodyEdit->setTextInteractionFlags(Qt::NoTextInteraction);
                });
                QObject::connect(selAllAct, &QAction::triggered, bodyEdit, [bodyEdit]() {
                    bodyEdit->selectAll();
                });

                menu->popup(bodyEdit->viewport()->mapToGlobal(pos));
            });
    }

    // ── Layout ────────────────────────────────────────────────────────────────
    auto *content = new QVBoxLayout();
    content->setContentsMargins(16, 12, 16, 12);
    content->setSpacing(10);
    content->addLayout(header);
    content->addWidget(sep);
    content->addWidget(bodyEdit);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(toolbar);
    layout->addLayout(content);

    // ── Actions ───────────────────────────────────────────────────────────────
    QObject::connect(btnClose, &QPushButton::clicked, this, &QDialog::accept);

    QObject::connect(btnReply, &QPushButton::clicked, this, [this, from, subject, body]() {
        QString quoted = "\n\n--- Original Message ---\n" + body;
        emit composeRequested(from, "Re: " + subject, quoted);
        accept();
    });

    QObject::connect(btnReplyAll, &QPushButton::clicked, this, [this, client, from, toList, ccList, subject, body]() {
        // Everybody: the sender, the To stations AND the Cc stations - without
        // this station's own callsign, and each one once.
        const QString mine = client ? client->myCall() : QString();
        QStringList all;
        for (const QString &a : (from + " " + toList + " " + ccList).split(' ', Qt::SkipEmptyParts)) {
            const QString up = a.trimmed().toUpper();
            if (!mine.isEmpty() && (up == mine || up.startsWith(mine + "@"))) continue;
            if (!all.contains(up, Qt::CaseInsensitive)) all << a.trimmed();
        }
        QString allTo = all.join(" ");
        QString quoted = "\n\n--- Original Message ---\n" + body;
        emit composeRequested(allTo, "Re: " + subject, quoted);
        accept();
    });

    QObject::connect(btnForward, &QPushButton::clicked, this, [this, subject, body, files]() {
        // The attached files do not travel with a forward: said, not hidden.
        if (!files.isEmpty()) {
            QStringList names; for (const auto &f : files) names << f.first;
            const auto ans = QMessageBox::warning(this, tr("Forward"),
                tr("This message has %1 attached file(s):\n  %2\n\nThey are NOT copied into the forward. "
                   "To send them on, save them here first, then attach them in the new message.\n\n"
                   "Forward the text only?").arg(files.size()).arg(names.join("\n  ")),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (ans != QMessageBox::Yes) return;
        }
        QString fwdBody = "\n\n--- Forwarded Message ---\n" + body;
        emit composeRequested("", "Fwd: " + subject, fwdBody);
        accept();
    });

    QObject::connect(btnEditNew, &QPushButton::clicked, this, [this, from, subject, body]() {
        emit composeRequested(from, subject, body);
        accept();
    });

    QObject::connect(btnDelete, &QPushButton::clicked, this, [this, client, box, mid]() {
        auto btn = QMessageBox::question(this, "Delete", "Delete this message?",
                                         QMessageBox::Yes | QMessageBox::No);
        if (btn == QMessageBox::Yes) {
            // The window closes when Pat HAS deleted it; a refusal is shown here.
            auto *ctx = new QObject(this);
            QObject::connect(client, &PatClient::messageDeleted, ctx,
                [this, ctx, box, mid](const QString &b, const QString &m) {
                    if (b != box || m != mid) return;
                    ctx->deleteLater();
                    emit deleted();
                    accept();
                });
            QObject::connect(client, &PatClient::messageDeleteFailed, ctx,
                [this, ctx, box, mid](const QString &b, const QString &m, const QString &why) {
                    if (b != box || m != mid) return;
                    ctx->deleteLater();
                    QMessageBox::critical(this, "Not deleted",
                        "Pat did not delete this message:\n\n" + why);
                });
            client->deleteMessage(box, mid);
        }
    });

    QObject::connect(btnArchive, &QPushButton::clicked, this, [client, box, mid, btnArchive]() {
        // Really moves the message to the Archive. (The button used to close
        // the window and move nothing.)
        btnArchive->setEnabled(false);
        client->archiveMessage(box, mid);
    });
    QObject::connect(client, &PatClient::messageArchived, this, [this, mid](const QString &, const QString &m) {
        if (m != mid) return;
        emit archived();
        emit deleted();        // the mailbox this message was in must redraw
        accept();
    });
    QObject::connect(client, &PatClient::messageArchiveFailed, this, [this, btnArchive](const QString &why) {
        btnArchive->setEnabled(true);
        QMessageBox::warning(this, tr("Archive"), tr("The message was NOT archived:\n%1").arg(why));
    });
    if (box == "archive") btnArchive->setVisible(false);    // it is already there

    if (btnCopy) {
        QObject::connect(btnCopy, &QPushButton::clicked, this, [btnCopy, bodyEdit, body]() {
            QString text;
            if (bodyEdit->textCursor().hasSelection()) {
                text = bodyEdit->textCursor().selectedText();
                text.replace(QChar::ParagraphSeparator, '\n');
            } else {
                text = body;
            }
            QApplication::clipboard()->setText(text);
            bodyEdit->setTextInteractionFlags(Qt::NoTextInteraction);
            btnCopy->setText("Copied ✓");
            QTimer::singleShot(1500, btnCopy, [btnCopy]() { btnCopy->setText("Copy"); });
        });
    }

    if (touchMode) {
        QWidget *parentWin = parentWidget() ? parentWidget()->window() : nullptr;
        QRect bounds = parentWin ? parentWin->geometry()
                                 : QApplication::primaryScreen()->availableGeometry();
        const int margin = 32;
        setGeometry(bounds.adjusted(margin, margin, -margin, -margin));
    }
}
