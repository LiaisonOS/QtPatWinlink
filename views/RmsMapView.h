//
// Author  : Sylvain Deguire (VA2OPS)
// Date    : December 2026
// Purpose : Map of the Winlink stations shown in the RMS list.
//
//           Each station of the list is a pin, placed at the centre of its
//           grid square (the same grid Pat computes the distance from). The
//           map shows exactly what the list shows: same band, modem, search
//           and favourites filters. Tiles come from the local offline map
//           server of LiaisonOS (no Internet needed); without tiles the pins
//           are drawn on a plain grid.
//
#pragma once

#include <QWidget>
#include <QHash>
#include <QSet>
#include <QPixmap>
#include <QVector>
#include <QString>
#include <QPoint>

class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;

class RmsMapView : public QWidget {
    Q_OBJECT
public:
    struct Pin {
        QString call;            // station callsign (one pin per station)
        double  lat = 0, lon = 0;
        int     quality = -1;    // best predicted link quality of its channels, -1 = unknown
        int     channels = 1;    // how many lines of the list belong to it
        bool    favourite = false;
    };

    explicit RmsMapView(QWidget *parent = nullptr);

    void setPins(const QVector<Pin> &pins);          // replaces what is shown
    void setHome(double lat, double lon);            // this station
    void setSelected(const QString &call);           // ring around one pin
    void fitAll();                                   // every pin (and home) in view

signals:
    void pinClicked(const QString &call);
    void pinDoubleClicked(const QString &call);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    QPointF project(double lat, double lon) const;
    QPointF screenOf(double lat, double lon) const;
    int     pinAt(const QPoint &p) const;            // index of the pin under the point, -1 = none
    void    requestTile(int x, int y);
    void    askServices();
    void    startTileServer();                       // the offline map server, when it is not up yet
    void    zoomBy(int dz, const QPoint *about = nullptr);
    void    clampView();
    void    placeButtons();

    QNetworkAccessManager *m_net = nullptr;
    QString m_tmpl;                                  // tile URL with {z}/{x}/{y}; empty = no map yet
    int     m_minZoom = 0, m_maxZoom = 12;
    int     m_tjPending = 0;
    double  m_bestScore = -1.0;
    QString m_bestTmpl; int m_bestMin = 0, m_bestMax = 12;
    int     m_srcGen = 0, m_svcTries = 0, m_mapState = 0;   // 0 looking, 1 server silent, 2 no map set
    bool    m_serverTried = false;
    QHash<QString, QPixmap> m_cache;
    QSet<QString>           m_pending;
    QHash<QString, qint64>  m_failed;

    QVector<Pin> m_pins;
    QString m_selected;
    bool    m_hasHome = false; double m_homeLat = 0, m_homeLon = 0;
    bool    m_fitted = false;                        // the first set of pins is fitted once

    double m_centerLat = 30.0, m_centerLon = -40.0;
    int    m_zoom = 2;
    int    m_wheelAcc = 0;
    bool   m_dragging = false, m_moved = false;
    QPoint m_dragLast, m_pressAt;
    QPushButton *m_in = nullptr, *m_out = nullptr, *m_fit = nullptr;
};
