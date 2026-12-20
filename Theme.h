#pragma once
//
// QtPatWinlink — Theme.h
// Author : Sylvain Deguire (VA2OPS)
// Accent that follows the LiaisonOS theme the operator picked in the Theme
// Selector (user.json "theme" -> dashboard-<theme>.qss "accent=/bg=/mid="
// marker, the single source of truth shared with QtDashboard / Mesh25). It
// replaces QtPatWinlink's legacy orange (#ffa500) and its green toggle accent
// (#4ade80 / #1a3a1a). Semantic colours (red = danger, grays) stay. Read ONCE
// and cached — the app is launched per mode, so a theme change lands next start.
//
#include <QString>
#include <QFile>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace patTheme {
namespace detail {

struct Shades { QString accent = "#ffa500", bg = "#1a3a1a", mid = "#cc7a00"; };

inline const Shades &shades()
{
    static Shades s;
    static bool done = false;
    if (done) return s;
    done = true;
    QString theme = QStringLiteral("olive");
    QFile uj(QDir::homePath() + "/.config/liaisonos/user.json");
    if (uj.open(QIODevice::ReadOnly)) {
        const QString t = QJsonDocument::fromJson(uj.readAll())
                              .object().value(QStringLiteral("theme")).toString();
        if (!t.isEmpty()) theme = t.toLower();
        uj.close();
    }
    QFile q("/opt/liaisonos/conf/themes/dashboard-" + theme + ".qss");
    if (q.open(QIODevice::ReadOnly)) {
        const QString c = QString::fromUtf8(q.readAll());
        q.close();
        const QRegularExpressionMatch m = QRegularExpression(
            QStringLiteral("accent=(#[0-9a-fA-F]{6})\\s+bg=(#[0-9a-fA-F]{6})"
                           "\\s+mid=(#[0-9a-fA-F]{6})")).match(c);
        if (m.hasMatch()) { s.accent = m.captured(1); s.bg = m.captured(2); s.mid = m.captured(3); }
    }
    return s;
}

}  // namespace detail

inline QString accent() { return detail::shades().accent; }
inline QString mid()    { return detail::shades().mid; }
inline QString bg()     { return detail::shades().bg; }

// Recolour a stylesheet authored in the legacy palette onto the active theme.
inline QString themed(QString css)
{
    const detail::Shades &s = detail::shades();
    css.replace(QLatin1String("#ffa500"), s.accent);
    css.replace(QLatin1String("#ffb733"), s.accent);   // light-orange hover
    css.replace(QLatin1String("#cc7a00"), s.mid);       // pressed (darker)
    css.replace(QLatin1String("#4ade80"), s.accent);    // green toggle accent
    css.replace(QLatin1String("#1a3a1a"), s.bg);        // green toggle bg
    return css;
}

}  // namespace patTheme
