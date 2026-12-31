//
// Author  : Sylvain Deguire (VA2OPS)
// Date    : December 2026
// Purpose : Map of the Winlink stations shown in the RMS list (see RmsMapView.h).
//

#include "Theme.h"
#include "RmsMapView.h"
#include <QPainter>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QResizeEvent>
#include <QPushButton>
#include <QTimer>
#include <QDateTime>
#include <QDir>
#include <QProcess>
#include <QStandardPaths>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QImageReader>
#include <QUrl>
#include <cmath>

static constexpr double TILE = 256.0;

static bool drawable(const QString &fmtIn)
{
    const QString fmt = fmtIn.toLower();
    if (fmt.isEmpty() || fmt == QLatin1String("jpg")) return true;
    return QImageReader::supportedImageFormats().contains(fmt.toLatin1());
}

RmsMapView::RmsMapView(QWidget *parent) : QWidget(parent)
{
    setMinimumHeight(200);
    m_net = new QNetworkAccessManager(this);
    connect(m_net, &QNetworkAccessManager::finished, this, [this](QNetworkReply *r) {
        r->deleteLater();
        const QString path = r->url().path();
        if (path.endsWith(QLatin1String("/services"))) {
            // ---- which map sets does the local server have? ----
            if (!m_tmpl.isEmpty()) return;
            if (r->error() != QNetworkReply::NoError) {
                if (!m_serverTried) { m_serverTried = true; startTileServer(); }
                ++m_svcTries;
                if (m_svcTries > 4) m_mapState = 1;
                QTimer::singleShot(m_svcTries < 20 ? 1500 : 15000, this, &RmsMapView::askServices);
                update();
                return;
            }
            const QJsonArray arr = QJsonDocument::fromJson(r->readAll()).array();
            if (arr.isEmpty()) { m_mapState = 2; QTimer::singleShot(15000, this, &RmsMapView::askServices); update(); return; }
            m_tjPending = 0; m_bestScore = -1.0; m_bestTmpl.clear();
            for (const QJsonValue &v : arr) {
                const QString url = v.toObject().value(QStringLiteral("url")).toString();
                if (url.isEmpty()) continue;
                ++m_tjPending;
                m_net->get(QNetworkRequest(QUrl(url)));
            }
            return;
        }
        if (path.contains(QLatin1String("/tiles/"))) {
            // ---- one tile ----
            const QString k = r->request().attribute(QNetworkRequest::User).toString();
            if (r->request().attribute(QNetworkRequest::Attribute(QNetworkRequest::User + 1)).toInt() != m_srcGen) return;
            m_pending.remove(k);
            if (m_cache.size() >= 400) {                 // memory: other zoom levels go first
                const QString mine = QString::number(m_zoom) + QLatin1Char('/');
                for (auto it = m_cache.begin(); it != m_cache.end(); )
                    if (it.key().startsWith(mine)) ++it; else it = m_cache.erase(it);
                if (m_cache.size() >= 400) m_cache.clear();
            }
            const QByteArray body = r->readAll();
            QPixmap pm;
            if (r->error() == QNetworkReply::ContentNotFoundError
                || (r->error() == QNetworkReply::NoError && body.isEmpty())) m_cache.insert(k, QPixmap());
            else if (r->error() == QNetworkReply::NoError && pm.loadFromData(body)) m_cache.insert(k, pm);
            else m_failed.insert(k, QDateTime::currentMSecsSinceEpoch());
            update();
            return;
        }
        // ---- the description of one map set: the WIDEST one wins (stations are worldwide) ----
        if (m_tjPending > 0) --m_tjPending;
        if (r->error() == QNetworkReply::NoError) {
            const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
            const QJsonArray tiles = o.value(QStringLiteral("tiles")).toArray();
            if (!tiles.isEmpty() && drawable(o.value(QStringLiteral("format")).toString())) {
                const QJsonArray b = o.value(QStringLiteral("bounds")).toArray();
                double score = 0.5;                       // a set that does not say what it covers
                if (b.size() == 4)
                    score = std::fabs((b[2].toDouble() - b[0].toDouble()) * (b[3].toDouble() - b[1].toDouble()));
                if (score > m_bestScore) {
                    m_bestScore = score;
                    m_bestTmpl  = tiles.first().toString();
                    m_bestMin   = o.value(QStringLiteral("minzoom")).toInt(0);
                    m_bestMax   = o.value(QStringLiteral("maxzoom")).toInt(12);
                }
            }
        }
        if (m_tjPending == 0 && m_tmpl.isEmpty()) {
            if (!m_bestTmpl.isEmpty()) {
                m_tmpl = m_bestTmpl; m_minZoom = m_bestMin; m_maxZoom = m_bestMax;
                ++m_srcGen; m_cache.clear(); m_pending.clear(); m_failed.clear();
                m_zoom = qBound(m_minZoom, m_zoom, m_maxZoom);
                clampView();
            } else {
                m_mapState = 2;
                QTimer::singleShot(30000, this, &RmsMapView::askServices);
            }
            update();
        }
    });
    askServices();

    const QString css = QStringLiteral(
        "QPushButton{background:rgba(30,30,30,220);color:%1;border:2px solid %1;border-radius:6px;"
        "font-size:20px;font-weight:bold;padding:0px;margin:0px;}"
        "QPushButton:hover{background:rgba(60,60,60,230);}"
        "QPushButton:pressed{background:%1;color:#000;}").arg(patTheme::accent());
    m_in  = new QPushButton(QStringLiteral("+"), this);
    m_out = new QPushButton(QStringLiteral("−"), this);
    m_fit = new QPushButton(QStringLiteral("All"), this);
    for (QPushButton *b : { m_in, m_out, m_fit }) {
        b->setFixedSize(44, 44); b->setFocusPolicy(Qt::NoFocus); b->setStyleSheet(css);
    }
    m_fit->setStyleSheet(css + QStringLiteral("QPushButton{font-size:13px;}"));
    m_fit->setToolTip(tr("Show every station of the list"));
    connect(m_in,  &QPushButton::clicked, this, [this] { zoomBy(+1); });
    connect(m_out, &QPushButton::clicked, this, [this] { zoomBy(-1); });
    connect(m_fit, &QPushButton::clicked, this, [this] { fitAll(); });
    placeButtons();

    auto *again = new QTimer(this);                       // failed tiles are asked again every 30 s
    again->setInterval(30000);
    connect(again, &QTimer::timeout, this, [this] { if (!m_failed.isEmpty()) update(); });
    again->start();
}

void RmsMapView::askServices()
{
    if (!m_tmpl.isEmpty()) return;
    m_net->get(QNetworkRequest(QUrl(QStringLiteral("http://localhost:1982/services"))));
}

// The offline map server of LiaisonOS (the same one the logger and the
// propagation app use). Started here when nothing answers on its port and
// map sets are installed - it then keeps running for the other apps too.
void RmsMapView::startTileServer()
{
    const QString dir = QDir(QDir::homePath() + "/.local/share/liaisonos/mbtileserver/tilesets").canonicalPath();
    if (dir.isEmpty() || QDir(dir).entryList({ "*.mbtiles" }, QDir::Files).isEmpty()) return;
    QString bin = QStandardPaths::findExecutable(QStringLiteral("mbtileserver"));
    if (bin.isEmpty()) bin = QStringLiteral("/usr/local/bin/mbtileserver");
    QProcess::startDetached(bin, { "--port", "1982", "-d", dir, "--enable-fs-watch" });
}

void RmsMapView::placeButtons()
{
    const int x = width() - 44 - 10;
    m_in->move(x, 10); m_out->move(x, 60); m_fit->move(x, 110);
}

QPointF RmsMapView::project(double lat, double lon) const
{
    const double n = TILE * std::pow(2.0, m_zoom);
    const double r = qBound(-85.0, lat, 85.0) * M_PI / 180.0;
    return QPointF((lon + 180.0) / 360.0 * n,
                   (1.0 - std::log(std::tan(r) + 1.0 / std::cos(r)) / M_PI) / 2.0 * n);
}

QPointF RmsMapView::screenOf(double lat, double lon) const
{
    const QPointF c = project(m_centerLat, m_centerLon), p = project(lat, lon);
    const double n = TILE * std::pow(2.0, m_zoom);
    double dx = p.x() - c.x();
    while (dx >  n / 2.0) dx -= n;                        // the short way round the world
    while (dx < -n / 2.0) dx += n;
    return QPointF(width() / 2.0 + dx, p.y() - c.y() + height() / 2.0);
}

void RmsMapView::setPins(const QVector<Pin> &pins)
{
    m_pins = pins;
    if (!m_fitted && !m_pins.isEmpty()) fitAll();         // first time only: the operator's view is kept afterwards
    update();
}

void RmsMapView::setHome(double lat, double lon)
{
    m_hasHome = true; m_homeLat = lat; m_homeLon = lon;
    if (!m_fitted) { m_centerLat = qBound(-80.0, lat, 80.0); m_centerLon = lon; }
    update();
}

void RmsMapView::setSelected(const QString &call) { if (m_selected != call) { m_selected = call; update(); } }

void RmsMapView::fitAll()
{
    if (m_pins.isEmpty() && !m_hasHome) return;
    // Longitudes are taken relative to home (or the first pin) so a set that
    // straddles the date line is not spread over the whole world.
    const double ref = m_hasHome ? m_homeLon : m_pins.first().lon;
    double w = 1e9, e = -1e9, s = 1e9, nn = -1e9;
    auto take = [&](double la, double lo) {
        double d = lo - ref; while (d > 180) d -= 360; while (d < -180) d += 360;
        w = qMin(w, d); e = qMax(e, d); s = qMin(s, la); nn = qMax(nn, la);
    };
    for (const Pin &p : m_pins) take(p.lat, p.lon);
    if (m_hasHome) take(m_homeLat, m_homeLon);
    m_centerLon = ref + (w + e) / 2.0;
    while (m_centerLon > 180) m_centerLon -= 360;
    while (m_centerLon < -180) m_centerLon += 360;
    auto my = [](double la) { const double r = qBound(-85.0, la, 85.0) * M_PI / 180.0;
                              return (1.0 - std::log(std::tan(r) + 1.0 / std::cos(r)) / M_PI) / 2.0; };
    const double yMid = (my(s) + my(nn)) / 2.0;
    m_centerLat = std::atan(std::sinh(M_PI * (1.0 - 2.0 * yMid))) * 180.0 / M_PI;
    const int ww = qMax(64, width()), hh = qMax(64, height());
    int best = m_minZoom;
    for (int z = m_maxZoom; z >= m_minZoom; --z) {
        const double n = TILE * std::pow(2.0, z);
        if ((e - w) / 360.0 * n < ww * 0.85 && std::fabs(my(s) - my(nn)) * n < hh * 0.85) { best = z; break; }
    }
    m_zoom = qBound(m_minZoom, best, m_maxZoom);
    m_fitted = true;
    clampView();
    update();
}

void RmsMapView::zoomBy(int dz, const QPoint *about)
{
    const int z = qBound(m_minZoom, m_zoom + dz, m_maxZoom);
    if (z == m_zoom) return;
    if (about) {                                          // keep the place under the pointer where it is
        const QPointF c = project(m_centerLat, m_centerLon);
        const double f = std::pow(2.0, z - m_zoom);
        const double px = (c.x() + about->x() - width() / 2.0) * f - (about->x() - width() / 2.0);
        const double py = (c.y() + about->y() - height() / 2.0) * f - (about->y() - height() / 2.0);
        const double n = TILE * std::pow(2.0, z);
        m_centerLon = px / n * 360.0 - 180.0;
        m_centerLat = std::atan(std::sinh(M_PI * (1.0 - 2.0 * py / n))) * 180.0 / M_PI;
    }
    m_zoom = z;
    m_fitted = true;
    clampView();
    update();
}

void RmsMapView::clampView()
{
    while (m_zoom < m_maxZoom && TILE * std::pow(2.0, m_zoom) < height()) ++m_zoom;   // no bands above/below
    const double n = TILE * std::pow(2.0, m_zoom), half = height() / 2.0;
    const QPointF c = project(m_centerLat, m_centerLon);
    const double cy = (n <= height()) ? n / 2.0 : qBound(half, c.y(), n - half);
    m_centerLat = std::atan(std::sinh(M_PI * (1.0 - 2.0 * cy / n))) * 180.0 / M_PI;
    while (m_centerLon > 180) m_centerLon -= 360;
    while (m_centerLon < -180) m_centerLon += 360;
}

void RmsMapView::requestTile(int x, int y)
{
    if (m_tmpl.isEmpty()) return;
    const QString k = QStringLiteral("%1/%2/%3").arg(m_zoom).arg(x).arg(y);
    if (m_cache.contains(k) || m_pending.contains(k)) return;
    if (m_failed.contains(k) && QDateTime::currentMSecsSinceEpoch() - m_failed.value(k) < 30000) return;
    m_pending.insert(k);
    QString url = m_tmpl;
    url.replace(QStringLiteral("{z}"), QString::number(m_zoom))
       .replace(QStringLiteral("{x}"), QString::number(x)).replace(QStringLiteral("{y}"), QString::number(y));
    QNetworkRequest req((QUrl(url)));
    req.setAttribute(QNetworkRequest::User, k);
    req.setAttribute(QNetworkRequest::Attribute(QNetworkRequest::User + 1), m_srcGen);
    m_net->get(req);
}

static QColor qualityColor(int q)
{
    if (q >= 70) return QColor("#51cf66");
    if (q >= 40) return QColor("#fcc419");
    if (q >= 0)  return QColor("#ff6b6b");
    return QColor("#9aa4ad");                             // no prediction
}

void RmsMapView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.fillRect(rect(), QColor("#101418"));

    const int side = int(std::pow(2.0, m_zoom));
    const QPointF c = project(m_centerLat, m_centerLon);
    const QPointF o(c.x() - width() / 2.0, c.y() - height() / 2.0);
    if (!m_tmpl.isEmpty()) {
        const int tx0 = int(std::floor(o.x() / TILE)), tx1 = int(std::floor((o.x() + width()) / TILE));
        const int ty0 = int(std::floor(o.y() / TILE)), ty1 = int(std::floor((o.y() + height()) / TILE));
        for (int tx = tx0; tx <= tx1; ++tx)
            for (int ty = ty0; ty <= ty1; ++ty) {
                if (ty < 0 || ty >= side) continue;
                const int mx = ((tx % side) + side) % side;
                const QRectF dst(tx * TILE - o.x(), ty * TILE - o.y(), TILE, TILE);
                const QString k = QStringLiteral("%1/%2/%3").arg(m_zoom).arg(mx).arg(ty);
                const auto it = m_cache.constFind(k);
                if (it != m_cache.constEnd() && !it->isNull()) p.drawPixmap(dst, *it, QRectF(it->rect()));
                else { p.fillRect(dst, QColor("#182028")); if (it == m_cache.constEnd()) requestTile(mx, ty); }
            }
    } else {
        // No map tiles: the pins are still drawn, on a plain latitude/longitude grid.
        p.setPen(QPen(QColor("#24303a"), 1));
        for (int lo = -180; lo <= 180; lo += 30) { const double x = screenOf(0, lo).x(); p.drawLine(QPointF(x, 0), QPointF(x, height())); }
        for (int la = -60; la <= 60; la += 30)   { const double y = screenOf(la, m_centerLon).y(); p.drawLine(QPointF(0, y), QPointF(width(), y)); }
        static const char *const why[] = { "Looking for the offline map…",
                                           "No offline map server: stations shown on a plain grid.",
                                           "No offline map installed: stations shown on a plain grid." };
        p.setPen(QColor("#7a8792"));
        p.drawText(rect().adjusted(8, 0, -60, -6), Qt::AlignLeft | Qt::AlignBottom, QString::fromUtf8(why[qBound(0, m_mapState, 2)]));
    }

    // This station.
    if (m_hasHome) {
        const QPointF h = screenOf(m_homeLat, m_homeLon);
        p.setPen(QPen(Qt::black, 1)); p.setBrush(QColor(patTheme::accent()));
        p.drawRect(QRectF(h.x() - 6, h.y() - 6, 12, 12));
        p.setPen(Qt::white); p.drawText(QPointF(h.x() + 10, h.y() + 4), tr("ME"));
    }
    // The stations of the list. Names are written when there is room for them.
    const bool names = m_pins.size() <= 60 || m_zoom >= 6;
    int selIdx = -1;
    for (int i = 0; i < m_pins.size(); ++i) {
        const Pin &pin = m_pins[i];
        if (pin.call == m_selected) { selIdx = i; continue; }       // drawn last, on top
        const QPointF s = screenOf(pin.lat, pin.lon);
        if (s.x() < -20 || s.y() < -20 || s.x() > width() + 20 || s.y() > height() + 20) continue;
        p.setPen(QPen(pin.favourite ? QColor(patTheme::accent()) : QColor(0, 0, 0), pin.favourite ? 2 : 1));
        p.setBrush(qualityColor(pin.quality));
        p.drawEllipse(s, 6, 6);
        if (names) { p.setPen(QColor("#e8eef2")); p.drawText(QPointF(s.x() + 9, s.y() + 4), pin.call); }
    }
    if (selIdx >= 0) {
        const Pin &pin = m_pins[selIdx];
        const QPointF s = screenOf(pin.lat, pin.lon);
        p.setPen(QPen(QColor(patTheme::accent()), 3)); p.setBrush(qualityColor(pin.quality));
        p.drawEllipse(s, 9, 9);
        const QString label = pin.channels > 1 ? QString("%1  (%2)").arg(pin.call).arg(pin.channels) : pin.call;
        const QRectF box(s.x() + 13, s.y() - 11, p.fontMetrics().horizontalAdvance(label) + 10, 22);
        p.setPen(Qt::NoPen); p.setBrush(QColor(0, 0, 0, 200)); p.drawRoundedRect(box, 4, 4);
        p.setPen(QColor(patTheme::accent())); p.drawText(box, Qt::AlignCenter, label);
    }

    // ---- legend: what the colours mean (bottom-left, always in view) ----
    {
        struct Row { QColor c; const char *t; int kind; };          // kind 0 circle, 1 favourite ring, 2 ME square
        const Row rows[] = {
            { QColor("#51cf66"), "Link quality 70 % or more", 0 },
            { QColor("#fcc419"), "Link quality 40 to 69 %",   0 },
            { QColor("#ff6b6b"), "Link quality under 40 %",   0 },
            { QColor("#9aa4ad"), "No prediction",             0 },
            { QColor("#9aa4ad"), "Favourite (orange outline)", 1 },
            { QColor(patTheme::accent()), "Your station",     2 },
        };
        QFont f = p.font(); f.setPointSizeF(qMax(7.5, f.pointSizeF() - 1.0)); p.setFont(f);
        const QFontMetrics fm(f);
        const int n = int(sizeof(rows) / sizeof(rows[0])), lh = fm.height() + 3;
        int w = 0;
        for (const Row &r : rows) w = qMax(w, fm.horizontalAdvance(tr(r.t)));
        const QString head = tr("Predicted path to you");
        w = qMax(w, fm.horizontalAdvance(head) - 20);
        const bool note = m_tmpl.isEmpty();                         // the "plain grid" line sits at the very bottom
        const QRectF box(8, height() - (n + 1) * lh - 14 - (note ? 22 : 0), w + 38, (n + 1) * lh + 8);
        p.setPen(Qt::NoPen); p.setBrush(QColor(0, 0, 0, 185)); p.drawRoundedRect(box, 5, 5);
        p.setPen(QColor("#ffffff"));
        p.drawText(QPointF(box.left() + 8, box.top() + lh - 2), head);
        for (int i = 0; i < n; ++i) {
            const double y = box.top() + (i + 1) * lh + lh / 2.0 + 2;
            const QPointF c0(box.left() + 14, y);
            if (rows[i].kind == 2) { p.setPen(QPen(Qt::black, 1)); p.setBrush(rows[i].c); p.drawRect(QRectF(c0.x() - 5, c0.y() - 5, 10, 10)); }
            else {
                p.setPen(rows[i].kind == 1 ? QPen(QColor(patTheme::accent()), 2) : QPen(Qt::black, 1));
                p.setBrush(rows[i].c); p.drawEllipse(c0, 5, 5);
            }
            p.setPen(QColor("#e0e6ea"));
            p.drawText(QPointF(box.left() + 28, y + fm.ascent() / 2.0 - 1), tr(rows[i].t));
        }
    }
}

int RmsMapView::pinAt(const QPoint &pt) const
{
    int best = -1; double bestD = 14.0 * 14.0;            // a finger-sized target
    for (int i = 0; i < m_pins.size(); ++i) {
        const QPointF s = screenOf(m_pins[i].lat, m_pins[i].lon);
        const double d = (s.x() - pt.x()) * (s.x() - pt.x()) + (s.y() - pt.y()) * (s.y() - pt.y());
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

void RmsMapView::mousePressEvent(QMouseEvent *e)   { m_dragging = true; m_moved = false; m_dragLast = m_pressAt = e->pos(); }

void RmsMapView::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_dragging) return;
    if ((e->pos() - m_pressAt).manhattanLength() > 6) m_moved = true;
    if (!m_moved) return;
    const QPoint d = e->pos() - m_dragLast;
    m_dragLast = e->pos();
    const double n = TILE * std::pow(2.0, m_zoom);
    QPointF c = project(m_centerLat, m_centerLon) - QPointF(d.x(), d.y());
    m_centerLon = c.x() / n * 360.0 - 180.0;
    m_centerLat = std::atan(std::sinh(M_PI * (1.0 - 2.0 * c.y() / n))) * 180.0 / M_PI;
    m_fitted = true;
    clampView();
    update();
}

void RmsMapView::mouseReleaseEvent(QMouseEvent *e)
{
    const bool wasClick = m_dragging && !m_moved;
    m_dragging = false;
    if (!wasClick) return;
    const int i = pinAt(e->pos());
    if (i >= 0) { m_selected = m_pins[i].call; update(); emit pinClicked(m_selected); }
}

void RmsMapView::mouseDoubleClickEvent(QMouseEvent *e)
{
    const int i = pinAt(e->pos());
    if (i < 0) { QPoint at = e->pos(); zoomBy(+1, &at); return; }   // empty spot: zoom in there
    m_selected = m_pins[i].call; update();
    emit pinDoubleClicked(m_selected);
}

void RmsMapView::wheelEvent(QWheelEvent *e)
{
    m_wheelAcc += e->angleDelta().y();
    QPoint at = e->position().toPoint();
    while (m_wheelAcc >=  120) { zoomBy(+1, &at); m_wheelAcc -= 120; }
    while (m_wheelAcc <= -120) { zoomBy(-1, &at); m_wheelAcc += 120; }
    e->accept();
}

void RmsMapView::resizeEvent(QResizeEvent *) { placeButtons(); clampView(); update(); }
