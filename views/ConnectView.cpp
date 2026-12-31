//
// Author  : Sylvain Deguire (VA2OPS)
// Date    : May 2026
// Purpose : Connect view — RMS station list with band/modem filter
//

#include <QPair>
#include <QHash>
#include "Theme.h"
#include "RmsMapView.h"
#include "GridUtil.h"
#include <QStackedWidget>
#include <QCursor>
#include "ConnectView.h"
#include "LongPressFilter.h"
#include "../TouchStyle.h"
#include "ManualRmsDialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QScroller>
#include <QMenu>
#include <QAction>
#include <QMessageBox>

namespace {
// Table item that sorts by numeric value while displaying custom text.
class NumItem : public QTableWidgetItem {
public:
    NumItem(const QString &text, double v) : QTableWidgetItem(text), m_val(v) {}
    bool operator<(const QTableWidgetItem &other) const override {
        if (auto *o = dynamic_cast<const NumItem *>(&other))
            return m_val < o->m_val;
        return QTableWidgetItem::operator<(other);
    }
private:
    double m_val;
};
}

ConnectView::ConnectView(PatClient *client, bool touchMode, QWidget *parent)
    : QWidget(parent)
    , m_client(client)
    , m_touchMode(touchMode)
{
    int fontSize = touchMode ? 13 : 10;
    int rowH     = touchMode ? 48 : 28;

    QString baseStyle = QString(
        "QLineEdit, QLabel { color: #e0e0e0; font-size: %1pt; }"
        "QLineEdit { background: #1e1e1e; border: 1px solid #333333; border-radius: 4px; padding: 4px 8px; }"
    ).arg(fontSize);
    setStyleSheet(baseStyle);

    QStringList bands  = {"All Bands", "160m", "80m", "60m", "40m", "30m",
                          "20m", "17m", "15m", "12m", "10m", "6m", "2m", "70cm"};
    // (mercury / data2g / vardefm: stations of those modems, listed under their
    // own names by Pat 1.1.0 and later; with an older Pat these three show nothing)
    QStringList modems = {"All Modems", "varahf", "varafm", "ardop", "pactor",
                          "Packet 1200", "Packet 9600",
                          "mercury", "data2g", "vardefm"};

    QString filterBtnStyle = QString(
        "QPushButton { background: #1e1e1e; color: #e0e0e0; border: 1px solid #404040;"
        "  border-radius: %1px; %2 text-align: left; }"
        "QPushButton:hover { background: #2a2a2a; }"
    ).arg(touchMode ? 6 : 4)
     .arg(touchMode ? "font-size: 16px; min-height: 58px; padding-left: 20px; padding-right: 20px;"
                    : QString("font-size: %1pt; min-height: 30px; padding-left: 14px; padding-right: 14px;").arg(fontSize));

    // Menu styling — light text on dark bg, orange highlight with BLACK text
    // on hover. Without this, desktop mode falls back to Qt defaults which
    // can render black-on-black on dark themes.
    QString filterMenuStyle = touchMode ? touchStyle::menuStyle : QString(
        "QMenu { background: #1e1e1e; color: #e0e0e0;"
        "  border: 1px solid #404040; padding: 4px; }"
        "QMenu::item { padding: 6px 18px; color: #e0e0e0; }"
        "QMenu::item:selected { background: " + patTheme::accent() + "; color: #000000; }"
    );

    auto setBtnText = [](QPushButton *btn, const QString &label, const QString &value) {
        btn->setText(label + ": " + value + "    ▾");
    };

    auto makeFilterMenu = [filterMenuStyle, setBtnText](QPushButton *btn, const QStringList &options,
                                                        QString &valueRef, const QString &label,
                                                        std::function<void()> onChange) {
        auto *menu = new QMenu(btn);
        menu->setStyleSheet(filterMenuStyle);
        for (const QString &opt : options) {
            QAction *act = menu->addAction(opt);
            QObject::connect(act, &QAction::triggered, btn,
                [btn, opt, &valueRef, label, onChange, setBtnText]() {
                bool isAll = opt.startsWith("All");
                valueRef = isAll ? QString() : opt;
                setBtnText(btn, label, isAll ? "All" : opt);
                onChange();
            });
        }
        QObject::connect(btn, &QPushButton::clicked, btn, [btn, menu]() {
            menu->setMinimumWidth(btn->width());
            menu->popup(btn->mapToGlobal(QPoint(0, btn->height())));
        });
    };

    m_bandBtn  = new QPushButton("Band: All    ▾");
    m_modemBtn = new QPushButton("Modem: All    ▾");
    m_bandBtn->setStyleSheet(filterBtnStyle);
    m_modemBtn->setStyleSheet(filterBtnStyle);

    makeFilterMenu(m_bandBtn,  bands,  m_band,  "Band",  [this]() { applyFilters(); });
    makeFilterMenu(m_modemBtn, modems, m_modem, "Modem", [this]() { applyFilters(); });

    m_searchFilter = new QLineEdit();
    m_searchFilter->setPlaceholderText("Search callsign...");
    if (touchMode) m_searchFilter->setMinimumHeight(58);

    m_favOnlyBtn = new QPushButton("★ Favorites");
    m_favOnlyBtn->setCheckable(true);
    m_favOnlyBtn->setChecked(m_prefs.favoritesOnly());
    m_favOnlyBtn->setMinimumWidth(touchMode ? 200 : 130);
    m_favOnlyBtn->setStyleSheet(QString(
        "QPushButton { background: #1e1e1e; color: #e0e0e0; border: 1px solid #404040;"
        "  border-radius: %1px; %2 }"
        "QPushButton:hover { background: #2a2a2a; }"
        "QPushButton:checked { background: " + patTheme::accent() + "; color: #000000; font-weight: bold; border-color: " + patTheme::accent() + "; }"
    ).arg(touchMode ? 6 : 4)
     .arg(touchMode ? "font-size: 16px; min-height: 58px; padding: 0 24px;"
                    : QString("font-size: %1pt; padding: 5px 16px;").arg(fontSize)));
    QObject::connect(m_favOnlyBtn, &QPushButton::toggled, this, [this](bool on) {
        m_prefs.setFavoritesOnly(on);
        onSearchChanged(m_searchFilter->text());
    });

    auto *filterRow = new QHBoxLayout();
    filterRow->setSpacing(8);
    filterRow->addWidget(m_bandBtn);
    filterRow->addWidget(m_modemBtn);
    filterRow->addWidget(m_favOnlyBtn);
    filterRow->addWidget(m_searchFilter, 1);

    QString touchExtra = touchMode
        ? QString("font-size: 18px; min-height: 58px; padding: 0 22px;")
        : QString("padding: 5px 14px;");
    int btnRadius = touchMode ? 6 : 4;

    m_applyBtn = new QPushButton("Apply");
    m_applyBtn->setStyleSheet(QString(
        "QPushButton { background: " + patTheme::accent() + "; color: #000000; font-weight: bold; border: none; border-radius: %1px; %2 }"
        "QPushButton:hover { background: " + patTheme::accent() + "; }"
    ).arg(btnRadius).arg(touchExtra));
    m_refreshBtn = new QPushButton("↻ Update");
    m_refreshBtn->setStyleSheet(QString(
        "QPushButton { background: #2d2d2d; color: #e0e0e0; border: 1px solid #404040; border-radius: %1px; %2 }"
        "QPushButton:hover { background: #444444; }"
        "QPushButton:disabled { background: #1a1a1a; color: #666666; }"
    ).arg(btnRadius).arg(touchExtra));
    // Manual-entry button: for offline use (Winlink RMS list needs internet
    // to refresh) or to reach an unlisted BBS.
    m_manualBtn = new QPushButton("+ Manual");
    m_manualBtn->setStyleSheet(QString(
        "QPushButton { background: #2d2d2d; color: #e0e0e0; border: 1px solid #404040; border-radius: %1px; %2 }"
        "QPushButton:hover { background: #444444; }"
    ).arg(btnRadius).arg(touchExtra));
    filterRow->addWidget(m_applyBtn);
    filterRow->addWidget(m_refreshBtn);
    filterRow->addWidget(m_manualBtn);
    // List <-> Map: the same stations, same filters, shown on a map.
    m_mapBtn = new QPushButton(tr("Map"));
    m_mapBtn->setCheckable(true);
    m_mapBtn->setStyleSheet(m_manualBtn->styleSheet()
        + "QPushButton:checked { background: " + patTheme::accent() + "; color: #1a1a1a; border-color: " + patTheme::accent() + "; }");
    m_mapBtn->setToolTip(tr("Show the stations of the list on a map (same filters). "
                            "Click a station to select it; double-click it to connect."));
    filterRow->addWidget(m_mapBtn);

    m_table = new QTableWidget(0, 6, this);
    m_table->setHorizontalHeaderLabels({"Callsign", "Freq (MHz)", "Modem", "Dist (km)", "Quality %", "★"});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    m_table->verticalHeader()->setDefaultSectionSize(rowH);
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setStyleSheet(QString(
        "QTableWidget { background: #121212; color: #e0e0e0; gridline-color: #2a2a2a; font-size: %1pt; }"
        "QTableWidget::item { color: #e0e0e0; background: #121212; padding: 0 14px; }"
        "QTableWidget::item:selected { background: " + patTheme::accent() + "; color: #000000; }"
        "QHeaderView::section { background: #1e1e1e; color: #aaaaaa; border: none; padding: 6px 14px; font-size: %1pt; }"
    ).arg(fontSize));
    m_table->setSortingEnabled(true);

    m_connectBtn = new QPushButton("Connect");
    m_cancelBtn  = new QPushButton("Cancel");
    m_statusLabel = new QLabel();
    m_statusLabel->setStyleSheet("color: #aaaaaa; font-size: 10pt;");

    QString actionExtra = touchMode
        ? QString("font-size: 18px; font-weight: bold; min-height: 58px; padding: 0 26px;")
        : QString("padding: 6px 20px;");

    m_connectBtn->setStyleSheet(QString(
        "QPushButton { background: #2f9e44; color: white; border: none; border-radius: %1px; %2 }"
        "QPushButton:hover { background: #37b24d; }"
        "QPushButton:disabled { background: #333333; color: #666666; }"
    ).arg(btnRadius).arg(actionExtra));
    m_cancelBtn->setStyleSheet(QString(
        "QPushButton { background: #333333; color: white; border: none; border-radius: %1px; %2 }"
        "QPushButton:hover { background: #444444; }"
    ).arg(btnRadius).arg(actionExtra));

    auto *btnRow = new QHBoxLayout();
    btnRow->addWidget(m_statusLabel);
    btnRow->addStretch();
    btnRow->addWidget(m_cancelBtn);
    btnRow->addWidget(m_connectBtn);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(10);
    layout->addLayout(filterRow);
    m_map = new RmsMapView(this);
    m_viewStack = new QStackedWidget(this);
    m_viewStack->addWidget(m_table);
    m_viewStack->addWidget(m_map);
    layout->addWidget(m_viewStack, 1);
    layout->addLayout(btnRow);

    QObject::connect(m_mapBtn, &QPushButton::toggled, this, [this](bool on) {
        m_viewStack->setCurrentWidget(on ? static_cast<QWidget *>(m_map) : static_cast<QWidget *>(m_table));
        m_mapBtn->setText(on ? tr("List") : tr("Map"));
        if (on) { rebuildPins(); m_client->fetchConfig(); }      // (our own grid square comes with Pat's settings)
    });
    // This station's place on the map: the locator of Pat's own settings.
    QObject::connect(m_client, &PatClient::configReady, this, [this](const QJsonObject &cfg) {
        double lat = 0, lon = 0;
        if (GridUtil::gridToLatLon(cfg.value("locator").toString(), lat, lon)) m_map->setHome(lat, lon);
    });
    // A click on a pin selects that station in the list too (it tunes NO radio).
    QObject::connect(m_map, &RmsMapView::pinClicked, this, [this](const QString &call) {
        const QList<int> rows = rowsOf(call);
        if (rows.isEmpty()) return;
        m_table->setCurrentCell(rows.first(), 0);
        QStringList ch;
        for (int r : rows) ch << m_table->item(r, 1)->text() + " " + m_table->item(r, 2)->text();
        m_statusLabel->setText(QString("%1 — %2").arg(call, ch.mid(0, 4).join("  |  "))
                               + (ch.size() > 4 ? QString("  … (%1)").arg(ch.size()) : QString()));
    });
    QObject::connect(m_map, &RmsMapView::pinDoubleClicked, this, &ConnectView::connectFromMap);
    QObject::connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
        auto *cs = m_table->item(m_table->currentRow(), 0);
        m_map->setSelected(cs ? cs->text() : QString());
    });

    QObject::connect(m_client, &PatClient::rmsListReady, this, &ConnectView::onRmsListReady);
    // Only a failure of the station list itself means "offline". (Any Pat error used
    // to - a connect that got no answer left Connect greyed out until Apply.)
    QObject::connect(m_client, &PatClient::rmsListFailed, this, &ConnectView::onPatError);
    QObject::connect(m_connectBtn, &QPushButton::clicked, this, &ConnectView::onConnectClicked);
    QObject::connect(m_cancelBtn,  &QPushButton::clicked, this, &ConnectView::done);
    QObject::connect(m_applyBtn,   &QPushButton::clicked, this, &ConnectView::applyFilters);
    QObject::connect(m_refreshBtn, &QPushButton::clicked, this, &ConnectView::forceRefresh);
    QObject::connect(m_manualBtn,  &QPushButton::clicked, this, &ConnectView::openManualDialog);
    QObject::connect(m_searchFilter, &QLineEdit::textChanged, this, &ConnectView::onSearchChanged);

    // Right-click context menu — Edit/Delete for manual rows. Detection uses
    // the marker we set in reloadWithManualMerged() (Qt::UserRole+2 == true).
    // Style must be applied explicitly — bare QMenu inherits Qt defaults
    // and renders black-on-black on the dark palette.
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(m_table, &QTableWidget::customContextMenuRequested, this,
        [this, filterMenuStyle](const QPoint &pos) {
            Q_UNUSED(filterMenuStyle);
            openManualMenu(m_table->rowAt(pos.y()), m_table->viewport()->mapToGlobal(pos));
        });

    m_connectBtn->setEnabled(false);
    QObject::connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
        int row = m_table->currentRow();
        // Connect only enables when a row IS selected AND we're not in
        // the offline (pat-http-down) state. Offline blocks new sessions
        // but still lets the operator browse/edit — that's the whole
        // point of the offline mode.
        m_connectBtn->setEnabled(row >= 0 && !m_offline);
        if (row < 0) return;
        auto *cs    = m_table->item(row, 0);
        auto *freq  = m_table->item(row, 1);
        auto *modem = m_table->item(row, 2);
        if (cs && freq && modem)
            m_prefs.setLastSelected({cs->text(), freq->text(), modem->text()});
    });

    QObject::connect(m_table, &QTableWidget::cellClicked, this, [this](int row, int col) {
        if (col != 5) return;
        auto *cs    = m_table->item(row, 0);
        auto *freq  = m_table->item(row, 1);
        auto *modem = m_table->item(row, 2);
        auto *star  = m_table->item(row, 5);
        if (!cs || !freq || !modem || !star) return;
        m_prefs.toggleFavorite(cs->text(), freq->text(), modem->text());
        bool isFav = m_prefs.isFavorite(cs->text(), freq->text(), modem->text());
        star->setText(isFav ? "★" : "☆");
        star->setForeground(QColor(isFav ? patTheme::accent() : "#666666"));
    });

    // QSY on select: single-click a station row (any non-star cell) tunes the
    // rig to that station's dial frequency via Pat's /api/qsy — WITHOUT
    // connecting, so the operator sees the rig move before committing to an
    // RMS. The connect URL already carries ?freq=<kHz> and its scheme is the
    // transport (e.g. varafm:///CALL?freq=14074).
    QObject::connect(m_table, &QTableWidget::cellClicked, this, [this](int row, int col) {
        if (col == 5) return;                         // star col has its own handler
        if (m_listOnly) return;                       // no radio here: the list only
        // A session is dialing or passing traffic: a click in the list must
        // NOT move the radio off the frequency in use.
        if (m_sessionActive) {
            m_statusLabel->setText(tr("A session is in progress - the radio is not re-tuned."));
            return;
        }
        auto *cs = m_table->item(row, 0);
        if (!cs) return;
        const QString url = cs->data(Qt::UserRole).toString();
        const int s = url.indexOf("://");
        const int f = url.indexOf("freq=");
        if (s <= 0 || f < 0) return;                  // no transport/freq -> nothing to QSY
        const QString transport = url.left(s);
        QString freq = url.mid(f + 5);
        const int amp = freq.indexOf('&');
        if (amp >= 0) freq = freq.left(amp);
        freq = freq.trimmed();
        if (transport.isEmpty() || freq.isEmpty() || freq == "0") return;
        m_statusLabel->setText(QString("QSY %1 MHz (%2) ...")
                               .arg(freq.toDouble() / 1000.0, 0, 'f', 3).arg(transport));
        m_client->qsy(transport, freq);
    });

    // Show Pat's answer to the QSY so a failure is never silent.
    QObject::connect(m_client, &PatClient::qsyFinished, this,
        [this](const QString &transport, const QString &freqKhz, int status, const QString &detail) {
        const QString mhz = QString::number(freqKhz.toDouble() / 1000.0, 'f', 3);
        QString msg;
        if (status == 200)
            msg = QString("QSY %1 MHz OK (%2)").arg(mhz, transport);
        else if (status == 503)
            msg = QString("QSY failed: no rig control configured for %1 (503)").arg(transport);
        else if (status == 500)
            msg = QString("QSY failed: rig control error on %1, see Pat log (500)").arg(transport);
        else if (status == 0)
            msg = QString("QSY failed: Pat not reachable (%1)").arg(detail);
        else
            msg = QString("QSY failed: HTTP %1 %2").arg(status).arg(detail);
        m_statusLabel->setText(msg);
    });

    // Double-click any non-star cell = Connect to that station.
    QObject::connect(m_table, &QTableWidget::cellDoubleClicked, this,
        [this](int row, int col) {
            if (col == 5) return;   // star column has its own click handler
            if (m_listOnly) {       // list only: a double-click EDITS a manual station, dials nothing
                auto *cs = m_table->item(row, 0);
                if (cs && cs->data(Qt::UserRole + 2).toBool()) editManualStation(row);
                return;
            }
            // never a second connect over a session in progress, and none while offline
            if (m_sessionActive || m_offline) return;
            m_table->setCurrentCell(row, 0);
            onConnectClicked();
        });

    if (touchMode) {
        m_table->setSelectionMode(QAbstractItemView::SingleSelection);
        QScroller::grabGesture(m_table->viewport(), QScroller::LeftMouseButtonGesture);
        // No right mouse button on a touch screen: a long press on a manual
        // station opens the same Edit / Delete menu.
        auto *longPress = new LongPressFilter(m_table->viewport());
        QObject::connect(longPress, &LongPressFilter::longPressed, this, [this](const QPoint &p) {
            openManualMenu(m_table->rowAt(p.y()), m_table->viewport()->mapToGlobal(p));
        });
    }

    // Populate immediately from the on-disk cache so the operator sees
    // stations right away — even if pat-http isn't running yet. A live
    // fetch will overlay this once applyFilters() succeeds.
    if (m_prefs.hasCachedRmsList()) {
        m_lastRmsFetch = m_prefs.cachedRmsList();
        reloadWithManualMerged();
        m_statusLabel->setText(
            "Cached list from " +
            m_prefs.cachedRmsListTimestamp().toString("yyyy-MM-dd HH:mm"));
    } else {
        // No cache yet — manual entries still render, thanks to
        // reloadWithManualMerged() being manual-first.
        reloadWithManualMerged();
    }
}

void ConnectView::setDefaultFilters(const QString &band, const QString &modem)
{
    if (!band.isEmpty()) {
        m_band = band;
        m_bandBtn->setText("Band: " + band + "    ▾");
    }
    if (!modem.isEmpty()) {
        m_modem = modem;
        m_modemBtn->setText("Modem: " + modem + "    ▾");
    }
}

void ConnectView::openManualMenu(int row, const QPoint &globalPos)
{
    if (row < 0) return;
    auto *cs = m_table->item(row, 0);
    if (!cs || !cs->data(Qt::UserRole + 2).toBool()) return;   // not a manual station
    QMenu menu(this);
    menu.setStyleSheet(QStringLiteral(
        "QMenu { background: #2d2d2d; color: #e0e0e0; border: 1px solid #888; }"
        "QMenu::item { padding: 10px 26px; }"
        "QMenu::item:selected { background: #ffa500; color: #1a1a1a; }"));
    QAction *edit = menu.addAction(tr("Edit"));
    QAction *del  = menu.addAction(tr("Delete"));
    QAction *sel  = menu.exec(globalPos);
    if (sel == edit) editManualStation(row);
    else if (sel == del) deleteManualStation(row);
}

void ConnectView::refresh()
{
    applyFilters();
}

// Does a station of the list belong to this band / modem? Same rules as Pat
// uses when it filters the live list (the saved list is filtered HERE).
static bool stationMatches(const QJsonObject &s, const QString &band, const QString &modemIn)
{
    if (!band.isEmpty()) {
        static const QHash<QString, QPair<double, double>> bands = {
            {"160m", {1.8e6, 2.0e6}},  {"80m", {3.5e6, 4.0e6}},   {"60m", {5.2e6, 5.5e6}},
            {"40m", {7.0e6, 7.3e6}},   {"30m", {10.1e6, 10.2e6}}, {"20m", {14.0e6, 14.4e6}},
            {"17m", {18.0e6, 18.2e6}}, {"15m", {21.0e6, 21.5e6}}, {"12m", {24.8e6, 25.0e6}},
            {"10m", {28.0e6, 30.0e6}}, {"6m", {50.0e6, 54.0e6}},  {"2m", {144.0e6, 148.0e6}},
            {"70cm", {420.0e6, 450.0e6}} };
        auto hzOf = [&](const char *k) {
            const QJsonValue v = s.value(QLatin1String(k)).toObject().value("hz");
            return v.isString() ? v.toString().toDouble() : v.toDouble();
        };
        double hz = hzOf("freq");
        if (hz <= 0) hz = hzOf("dial");
        const auto it = bands.constFind(band);
        if (it != bands.constEnd() && !(hz >= it->first && hz <= it->second)) return false;
    }
    if (!modemIn.isEmpty()) {
        const QString modem = modemIn.toLower();
        const QString modes = s.value("modes").toString();
        if (modem == QLatin1String("varafm")) { if (!modes.startsWith("VARA FM")) return false; }
        else if (modem == QLatin1String("varahf")) {
            if (!modes.startsWith("VARA") || modes.startsWith("VARA FM")) return false;
        }
        // (spaces ignored on both sides, as Pat 1.1.0 does: "Packet 1200" and "Ion HF" match)
        else if (!QString(modes).toLower().remove(' ').contains(QString(modem).remove(' '))) return false;
    }
    return true;
}

void ConnectView::applyFilters()
{
    m_statusLabel->setText("Loading...");
    m_client->fetchRmsList(m_band, m_modem, false);
}

void ConnectView::forceRefresh()
{
    m_statusLabel->setText("Downloading fresh list...");
    m_refreshBtn->setEnabled(false);
    m_client->fetchRmsList(m_band, m_modem, true);
}

void ConnectView::onRmsListReady(const QJsonArray &stations)
{
    m_lastRmsFetch = stations;
    m_refreshBtn->setEnabled(true);
    // We got a live response — clear the offline state and persist so a
    // future cold start (no pat-http yet) still shows something useful.
    m_offline = false;
    m_connectBtn->setEnabled(m_table->currentRow() >= 0);
    // The saved list must hold ALL bands and modems, not only the ones looked
    // at last: a filtered answer replaces just its own part of the saved list.
    if (m_band.isEmpty() && m_modem.isEmpty()) {
        m_prefs.saveCachedRmsList(stations);
    } else {
        QJsonArray keep;
        for (const auto &v : m_prefs.cachedRmsList())
            if (!stationMatches(v.toObject(), m_band, m_modem)) keep.append(v);
        for (const auto &v : stations) keep.append(v);
        m_prefs.saveCachedRmsList(keep);
    }
    reloadWithManualMerged();
    m_statusLabel->setText(QString("Live — %1 stations").arg(stations.size()));
}

void ConnectView::onPatError(const QString &message)
{
    // Any PatClient network error while we were expecting a response
    // (typically /api/rmslist against a down pat-http). Fall back to the
    // cached list + manual entries silently — no banner. The operator knows
    // when they're off-grid; they keep the ability to view, filter and edit
    // manual entries. Connect is gated by m_offline elsewhere.
    m_offline = true;
    m_refreshBtn->setEnabled(true);
    m_connectBtn->setEnabled(false);
    // The saved list, filtered HERE by the Band and Modem buttons (they did
    // nothing without Pat: the list stayed on the band and modem used last).
    QJsonArray mine;
    const QJsonArray saved = m_prefs.cachedRmsList();
    for (const auto &v : saved)
        if (stationMatches(v.toObject(), m_band, m_modem)) mine.append(v);
    m_lastRmsFetch = mine;
    reloadWithManualMerged();
    const QString when = m_prefs.cachedRmsListTimestamp().toString("yyyy-MM-dd HH:mm");
    m_statusLabel->setText(saved.isEmpty()
        ? QString("Pat not reachable — no saved list yet")
        : QString("Saved list of %1 — %2 of %3 stations").arg(when).arg(mine.size()).arg(saved.size()));
}

void ConnectView::reloadWithManualMerged()
{
    // Shape each manual entry into the same JSON object structure Pat
    // returns for online RMS rows — that way onSearchChanged renders
    // manual and online stations identically (filters, star, prediction
    // column all just work). Manual rows also get an "__manual" flag we
    // read back in the renderer to draw the "M" badge and tag the item
    // for the right-click menu.
    QJsonArray merged;
    for (const auto &m : m_prefs.manualStations()) {
        QJsonObject o;
        o["callsign"] = m.callsign;
        o["modes"]    = m.modem;
        o["band"]     = m.band;
        QJsonObject dial;
        dial["hz"]   = QString::number(m.freq_hz, 'f', 0);
        dial["desc"] = QString::number(m.freq_hz / 1e6, 'f', 4) + " MHz";
        o["dial"]    = dial;
        o["distance"]   = 0;
        o["url"]        = ManualRmsDialog::buildConnectUrl(m);
        o["prediction"] = QJsonValue::Null;
        o["__manual"]   = true;                  // renderer marker
        o["__notes"]    = m.notes;
        merged.append(o);
    }
    // Manual first — cheap way to keep them near the top of the initial
    // render before the numeric sort by quality kicks in. Once the user
    // sorts by another column it doesn't matter.
    for (const auto &v : m_lastRmsFetch) merged.append(v);
    m_allStations = merged;
    onSearchChanged(m_searchFilter->text());
}

void ConnectView::openManualDialog()
{
    ManualRmsDialog dlg(m_touchMode, {}, this);
    if (dlg.exec() != QDialog::Accepted) return;
    const auto entry = dlg.result();
    m_prefs.addOrUpdateManual(entry);

    // Drop filters that would hide the new row — user's clear intent is
    // "connect to this station now", not "add it and let me hunt for it
    // under the current filter". Filter buttons snap back to All.
    bool filtersChanged = false;
    if (!m_band.isEmpty() && m_band != entry.band) {
        m_band.clear();
        m_bandBtn->setText("Band: All    ▾");
        filtersChanged = true;
    }
    if (!m_modem.isEmpty() && m_modem != entry.modem) {
        m_modem.clear();
        m_modemBtn->setText("Modem: All    ▾");
        filtersChanged = true;
    }
    if (m_prefs.favoritesOnly()) {
        m_prefs.setFavoritesOnly(false);
        m_favOnlyBtn->setChecked(false);
        filtersChanged = true;
    }
    if (!m_searchFilter->text().isEmpty()) {
        m_searchFilter->clear();   // triggers onSearchChanged which reloads
        filtersChanged = true;
    }
    // If filters didn't change (so no auto-reload), refresh manually. Note
    // that clearing m_searchFilter above already reloads via textChanged.
    if (!filtersChanged || m_searchFilter->text().isEmpty())
        reloadWithManualMerged();

    // Select + scroll to the new row so a single Connect tap sends it.
    for (int r = 0; r < m_table->rowCount(); ++r) {
        auto *cs = m_table->item(r, 0);
        if (cs && cs->text().trimmed().toUpper() == entry.callsign.trimmed().toUpper()
            && cs->data(Qt::UserRole + 2).toBool()) {
            m_table->setCurrentCell(r, 0);
            m_table->scrollToItem(cs, QAbstractItemView::PositionAtCenter);
            m_connectBtn->setEnabled(!m_offline);
            m_connectBtn->setFocus();
            break;
        }
    }

    m_statusLabel->setText(QString("Manual entry added: %1 — press Connect")
                            .arg(entry.callsign));
}

void ConnectView::editManualStation(int row)
{
    auto *cs = m_table->item(row, 0);
    if (!cs) return;
    QString callsign = cs->text();
    QString modem    = cs->data(Qt::UserRole + 1).toString();
    // Freq stored on the freq item as its numeric value (hz)
    auto *freqItem = m_table->item(row, 1);
    if (!freqItem) return;
    // NumItem stores hz as private m_val, but we also encoded it in the
    // JSON we built — look it up by re-scanning m_prefs to find the match.
    // Loose match on callsign+modem — freq comes from the prefs entry.
    // The row's OWN frequency decides which saved entry is meant: the same
    // callsign and modem may be saved on several frequencies.
    const double rowHz = cs->data(Qt::UserRole + 3).toDouble();
    const QList<RmsPrefs::ManualStation> all = m_prefs.manualStations();   // a copy: the list changes below
    for (const auto &m : all) {
        if (m.callsign.trimmed().toUpper() == callsign.trimmed().toUpper()
            && m.modem == modem && qAbs(m.freq_hz - rowHz) < 1.0) {
            ManualRmsDialog dlg(m_touchMode, m, this);
            if (dlg.exec() != QDialog::Accepted) return;
            // If key fields changed (freq/modem), remove old before add
            const RmsPrefs::ManualStation n = dlg.result();
            if (qAbs(n.freq_hz - m.freq_hz) >= 1.0 || n.modem != m.modem
                || n.callsign.trimmed().toUpper() != m.callsign.trimmed().toUpper())
                m_prefs.removeManual(m.callsign, m.freq_hz, m.modem);
            m_prefs.addOrUpdateManual(n);
            reloadWithManualMerged();
            return;
        }
    }
}

void ConnectView::deleteManualStation(int row)
{
    auto *cs = m_table->item(row, 0);
    if (!cs) return;
    QString callsign = cs->text();
    QString modem    = cs->data(Qt::UserRole + 1).toString();
    const double rowHz = cs->data(Qt::UserRole + 3).toDouble();
    auto ans = QMessageBox::question(this, tr("Delete manual station"),
        tr("Remove manual entry \"%1\" on %2, %3 MHz?").arg(callsign, modem)
            .arg(rowHz / 1e6, 0, 'f', 4));
    if (ans != QMessageBox::Yes) return;
    // Exactly the entry of this row: callsign + modem + ITS frequency.
    m_prefs.removeManual(callsign, rowHz, modem);
    reloadWithManualMerged();
}

void ConnectView::onSearchChanged(const QString &text)
{
    QString search = text.trimmed().toUpper();
    bool favOnly = m_prefs.favoritesOnly();

    m_table->setSortingEnabled(false);
    m_table->setRowCount(0);

    for (const auto &val : m_allStations) {
        QJsonObject s = val.toObject();
        QString callsign = s.value("callsign").toString().toUpper();
        if (!search.isEmpty() && !callsign.contains(search)) continue;

        // Quick freq/modem peek for fav check
        QJsonObject dialObjPeek = s.value("dial").toObject();
        QString freqPeek = dialObjPeek.value("desc").toString();
        if (freqPeek.isEmpty()) {
            const QJsonValue hzPeek = dialObjPeek.value("hz");
            double hz = hzPeek.isString() ? hzPeek.toString().toDouble() : hzPeek.toDouble();
            freqPeek = QString::number(hz / 1e6, 'f', 3) + " MHz";
        }
        QString modemPeek = s.value("modes").toString();
        if (favOnly && !m_prefs.isFavorite(callsign, freqPeek, modemPeek)) continue;

        int row = m_table->rowCount();
        m_table->insertRow(row);

        // dial is the tuning frequency {hz, khz, desc}
        QJsonObject dialObj = s.value("dial").toObject();
        // Pat sends the frequency as a NUMBER, the manual entries as text: both are read
        // (read as text only, every downloaded station sorted as 0).
        const QJsonValue hzVal = dialObj.value("hz");
        double hz = hzVal.isString() ? hzVal.toString().toDouble() : hzVal.toDouble();
        QString freqStr = dialObj.value("desc").toString();
        if (freqStr.isEmpty())
            freqStr = QString::number(hz / 1e6, 'f', 3) + " MHz";

        double dist = s.value("distance").toDouble();
        QString distStr = dist > 0 ? QString::number(dist, 'f', 1) : "";

        // Prediction link quality
        int quality = -1;
        if (!s.value("prediction").isNull() && s.value("prediction").isObject())
            quality = s.value("prediction").toObject().value("link_quality").toInt(-1);
        QString qualStr = quality >= 0 ? QString::number(quality) + " %" : "";

        const bool isManual = s.value("__manual").toBool(false);

        auto *callItem = new QTableWidgetItem(callsign);
        callItem->setData(Qt::UserRole,     s.value("url").toString());   // connect URL
        callItem->setData(Qt::UserRole + 1, s.value("modes").toString());
        callItem->setData(Qt::UserRole + 2, isManual);                    // for right-click menu
        callItem->setData(Qt::UserRole + 3, hz);                          // this row's own frequency (Hz)
        callItem->setData(Qt::UserRole + 4, s.value("gridsquare").toString());   // for the map
        callItem->setData(Qt::UserRole + 5, quality);
        if (isManual) {
            const QString notes = s.value("__notes").toString();
            callItem->setToolTip(notes.isEmpty()
                ? tr("Manual entry — right-click to edit or delete.")
                : tr("Manual entry — %1\n(right-click to edit or delete)").arg(notes));
            callItem->setForeground(QColor(patTheme::accent()));   // subtle orange tint
        }

        m_table->setItem(row, 0, callItem);
        m_table->setItem(row, 1, new NumItem(freqStr, hz));
        m_table->setItem(row, 2, new QTableWidgetItem(s.value("modes").toString()));
        m_table->setItem(row, 3, new NumItem(distStr, dist));
        auto *qualItem = new NumItem(qualStr, quality);
        qualItem->setTextAlignment(Qt::AlignCenter);
        if (quality >= 70)       qualItem->setForeground(QColor("#51cf66"));
        else if (quality >= 40)  qualItem->setForeground(QColor("#fcc419"));
        else if (quality >= 0)   qualItem->setForeground(QColor("#ff6b6b"));
        m_table->setItem(row, 4, qualItem);

        bool isFav = m_prefs.isFavorite(callsign, freqStr, s.value("modes").toString());
        // Manual entries prefix their marker onto the star column so the
        // operator can tell at a glance which rows came from the manual
        // list vs the Winlink RMS download.
        QString starText;
        if (isManual) starText = isFav ? "M★" : "M";
        else          starText = isFav ? "★"  : "☆";
        auto *starItem = new QTableWidgetItem(starText);
        starItem->setTextAlignment(Qt::AlignCenter);
        starItem->setForeground(QColor(isFav ? patTheme::accent() : (isManual ? patTheme::accent() : "#666666")));
        m_table->setItem(row, 5, starItem);
    }

    m_statusLabel->setText(QString("%1 stations").arg(m_table->rowCount()));

    m_table->setSortingEnabled(true);
    m_table->sortItems(4, Qt::DescendingOrder);
    rebuildPins();                                    // the map follows the list

    // Restore last selected row if still in the list
    auto last = m_prefs.lastSelected();
    if (last.isValid()) {
        for (int r = 0; r < m_table->rowCount(); ++r) {
            auto *cs    = m_table->item(r, 0);
            auto *freq  = m_table->item(r, 1);
            auto *modem = m_table->item(r, 2);
            if (cs && freq && modem &&
                cs->text()    == last.callsign &&
                freq->text()  == last.freq &&
                modem->text() == last.modem) {
                m_table->setCurrentCell(r, 0);
                m_table->scrollToItem(cs);
                break;
            }
        }
    }
}

// ---- the map: the stations of the list, one pin each ------------------------
QList<int> ConnectView::rowsOf(const QString &call) const
{
    QList<int> rows;
    for (int r = 0; r < m_table->rowCount(); ++r)
        if (m_table->item(r, 0) && m_table->item(r, 0)->text() == call) rows << r;
    return rows;
}

void ConnectView::rebuildPins()
{
    if (!m_map) return;
    QVector<RmsMapView::Pin> pins;
    QHash<QString, int> at;                           // callsign -> index in pins
    for (int r = 0; r < m_table->rowCount(); ++r) {
        auto *cs = m_table->item(r, 0);
        if (!cs) continue;
        double lat = 0, lon = 0;
        if (!GridUtil::gridToLatLon(cs->data(Qt::UserRole + 4).toString(), lat, lon)) continue;   // manual stations have no grid
        const int q = cs->data(Qt::UserRole + 5).toInt();
        const bool fav = m_table->item(r, 5) && m_table->item(r, 5)->text().contains(QChar(0x2605));
        const auto it = at.constFind(cs->text());
        if (it == at.constEnd()) {
            RmsMapView::Pin p; p.call = cs->text(); p.lat = lat; p.lon = lon; p.quality = q; p.favourite = fav;
            at.insert(p.call, pins.size()); pins.append(p);
        } else {
            RmsMapView::Pin &p = pins[*it];
            ++p.channels; p.quality = qMax(p.quality, q); p.favourite = p.favourite || fav;
        }
    }
    m_map->setPins(pins);
    auto *cur = m_table->item(m_table->currentRow(), 0);
    m_map->setSelected(cur ? cur->text() : QString());
}

// Double-click on a pin: connect to that station - in a Winlink mode only.
// A station with several channels in the list asks which one.
void ConnectView::connectFromMap(const QString &call)
{
    const QList<int> rows = rowsOf(call);
    if (rows.isEmpty()) return;
    if (m_listOnly) {
        m_statusLabel->setText(tr("%1 — station list only: start a Winlink mode from the Dashboard to connect.").arg(call));
        return;
    }
    if (m_sessionActive) { m_statusLabel->setText(tr("A session is in progress.")); return; }
    if (m_offline)       { m_statusLabel->setText(tr("Pat is not reachable: no connect now.")); return; }
    int row = rows.first();
    if (rows.size() > 1) {
        QMenu menu(this);
        menu.setStyleSheet(QStringLiteral(
            "QMenu { background: #2d2d2d; color: #e0e0e0; border: 1px solid #888; }"
            "QMenu::item { padding: 10px 26px; }"
            "QMenu::item:selected { background: #ffa500; color: #1a1a1a; }"));
        QAction *head = menu.addAction(tr("Connect to %1 on:").arg(call));
        head->setEnabled(false);
        for (int r : rows) {
            const QString q = m_table->item(r, 4) ? m_table->item(r, 4)->text() : QString();
            QAction *a = menu.addAction(QString("%1    %2%3").arg(m_table->item(r, 1)->text(), m_table->item(r, 2)->text(),
                                                                q.isEmpty() ? QString() : "    " + q));
            a->setData(r);
        }
        QAction *sel = menu.exec(QCursor::pos());
        if (!sel || !sel->data().isValid()) return;
        row = sel->data().toInt();
    }
    m_table->setCurrentCell(row, 0);
    onConnectClicked();
}

void ConnectView::setListOnly(bool on)
{
    m_listOnly = on;
    m_connectBtn->setVisible(!on);
    if (on) m_statusLabel->setToolTip(tr("Station list only: start a Winlink mode from the Dashboard to connect."));
}

void ConnectView::onConnectClicked()
{
    if (m_listOnly) return;
    int row = m_table->currentRow();
    if (row < 0) {
        m_statusLabel->setText("Select a station first.");
        return;
    }

    auto *callItem = m_table->item(row, 0);
    QString connectUrl = callItem->data(Qt::UserRole).toString();

    if (connectUrl.isEmpty()) {
        m_statusLabel->setText("No connect URL for this station.");
        return;
    }

    m_connectBtn->setEnabled(false);
    m_sessionActive = true;
    m_client->connect(connectUrl);

    // Open session console — it subscribes to WS events and shows live protocol exchange
    auto *console = new SessionConsole(m_client, m_touchMode, this->parentWidget());
    console->setAttribute(Qt::WA_DeleteOnClose);
    console->setConnectUrl(connectUrl);
    QObject::connect(console, &SessionConsole::retried, this, [this]() {
        m_sessionActive = true;            // Retry pressed in the session window
        m_connectBtn->setEnabled(false);
    });
    QObject::connect(console, &SessionConsole::sessionDone, this,
        [this](bool wasConnected) {
            m_sessionActive = false;           // the session is over, even with its window still open
            m_connectBtn->setEnabled(!m_offline);
            // Only navigate away (to Inbox) if a connection was actually
            // established. On failed connects, stay on RMS view so the
            // operator can try another station.
            if (wasConnected) emit done();
        });
    QObject::connect(console, &SessionConsole::retryWithoutQsy, this,
        [this](const QString &originalUrl) {
            // Strip ?freq=… and &bw=… so PAT doesn't try to rigctl the
            // radio again. QUrlQuery would be cleaner but pat's URLs are
            // triple-slash schemes (varahf:///CALL?…) that QUrl parses
            // oddly, so we do it by hand — locate the '?' and drop the
            // whole query string. bw isn't needed without freq anyway
            // (PAT falls back to the modem's configured default).
            QString stripped = originalUrl;
            int q = stripped.indexOf('?');
            if (q >= 0) stripped.truncate(q);
            m_connectBtn->setEnabled(false);
            m_sessionActive = true;
            m_client->connect(stripped);
            auto *retry = new SessionConsole(m_client, m_touchMode, this->parentWidget());
            retry->setAttribute(Qt::WA_DeleteOnClose);
            retry->setConnectUrl(stripped);  // no freq= now, so no re-loop
            QObject::connect(retry, &SessionConsole::retried, this, [this]() {
                m_sessionActive = true;
                m_connectBtn->setEnabled(false);
            });
            QObject::connect(retry, &SessionConsole::sessionDone, this,
                [this](bool wasConnected) {
                    m_sessionActive = false;
                    m_connectBtn->setEnabled(!m_offline);
                    if (wasConnected) emit done();
                });
            QObject::connect(retry, &QDialog::finished, this, [this](int) {
                m_sessionActive = false;
                m_connectBtn->setEnabled(!m_offline);
            });
            retry->show();
        });
    // Belt-and-suspenders: always re-enable the Connect button when the
    // dialog closes (including X-out before sessionDone has fired).
    QObject::connect(console, &QDialog::finished, this, [this, console](int) {
        // (a "Skip QSY & Retry" closes this window and opens the next one,
        // which has already set the flag again: only the last one clears it)
        if (!console->property("handedOver").toBool()) m_sessionActive = false;
        m_connectBtn->setEnabled(!m_offline && !m_sessionActive);
    });
    console->show();
}
