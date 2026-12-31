#pragma once
//
// QtPredict — GridUtil.h
// Author : Sylvain Deguire (VA2OPS)
// Maidenhead grid <-> lat/lon, done natively so QtPredict never needs the old
// et-api /api/geo/grid service. Accepts 4- or 6-char locators (e.g. FN35, FN35bl).
// Returns the CENTRE of the square. isValid() guards bad input.
//
#include <QString>
#include <cmath>

namespace GridUtil {

inline bool gridToLatLon(const QString &gridIn, double &lat, double &lon)
{
    const QString g = gridIn.trimmed().toUpper();
    if (g.size() < 4) return false;
    if (g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R') return false;
    if (g[2] < '0' || g[2] > '9' || g[3] < '0' || g[3] > '9') return false;

    lon = (g[0].unicode() - 'A') * 20.0 - 180.0;
    lat = (g[1].unicode() - 'A') * 10.0 -  90.0;
    lon += (g[2].unicode() - '0') * 2.0;
    lat += (g[3].unicode() - '0') * 1.0;

    if (g.size() >= 6 &&
        g[4] >= 'A' && g[4] <= 'X' && g[5] >= 'A' && g[5] <= 'X') {
        lon += (g[4].unicode() - 'A') * (2.0 / 24.0);
        lat += (g[5].unicode() - 'A') * (1.0 / 24.0);
        lon += (2.0 / 24.0) / 2.0;          // centre of sub-square
        lat += (1.0 / 24.0) / 2.0;
    } else {
        lon += 1.0;                          // centre of 2deg x 1deg field
        lat += 0.5;
    }
    return true;
}

// Great-circle distance in km (for the map info line).
inline double distanceKm(double lat1, double lon1, double lat2, double lon2)
{
    const double R = 6371.0, d2r = M_PI / 180.0;
    const double dLat = (lat2 - lat1) * d2r, dLon = (lon2 - lon1) * d2r;
    const double a = std::sin(dLat / 2) * std::sin(dLat / 2) +
                     std::cos(lat1 * d2r) * std::cos(lat2 * d2r) *
                     std::sin(dLon / 2) * std::sin(dLon / 2);
    return R * 2 * std::atan2(std::sqrt(a), std::sqrt(1 - a));
}

}  // namespace GridUtil
