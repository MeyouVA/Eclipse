#include "actions/theme/Theme.h"
#include "actions/theme/EclipseStyle.h"

#include <QApplication>
#include <QFile>
#include <QHash>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QSvgRenderer>

namespace Theme {

static bool readText(QString const& path, QString& out, QString* error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("Cannot read %1: %2").arg(path, file.errorString());
        return false;
    }
    out = QString::fromUtf8(file.readAll());
    return true;
}

bool apply(QApplication& app, QString const& resources, QString const& theme, QString* error)
{
    QString sheet, vars;
    if (!readText(resources + QStringLiteral("/stylesheets/Master.qss"), sheet, error)
        || !readText(resources + QStringLiteral("/stylesheets/") + theme + QStringLiteral(".vars"), vars, error))
        return false;

    QHash<QString, QString> values;
    for (QString const& line : vars.split(QLatin1Char('\n'))) {
        int const eq = int(line.indexOf(QLatin1Char('=')));
        if (eq > 0 && !line.trimmed().startsWith(QLatin1Char('#')))
            values.insert(line.left(eq).trimmed(), line.mid(eq + 1).trimmed());
    }
    values.insert(QStringLiteral("chevron"), resources + QStringLiteral("/stylesheets/chevron-") + theme + QStringLiteral(".svg"));
    static QRegularExpression const variable(QStringLiteral("\\$\\[(\\w+)\\]"));
    QString out;
    int last = 0;
    for (QRegularExpressionMatchIterator it = variable.globalMatch(sheet); it.hasNext();) {
        QRegularExpressionMatch const m = it.next();
        out += sheet.mid(last, m.capturedStart() - last);
        out += values.value(m.captured(1), QStringLiteral("magenta"));  // a missing name shows
        last = int(m.capturedEnd());
    }
    out += sheet.mid(last);

    // The palette too: widgets that paint themselves ask it, not the stylesheet.
    auto color = [&values](char const* name) { return QColor(values.value(QLatin1String(name), QStringLiteral("#808080"))); };
    app.setStyle(new EclipseStyle);
    QPalette palette;
    palette.setColor(QPalette::Window, color("window"));
    palette.setColor(QPalette::WindowText, color("text"));
    palette.setColor(QPalette::Base, color("base"));
    palette.setColor(QPalette::AlternateBase, color("panel"));
    palette.setColor(QPalette::Text, color("text"));
    palette.setColor(QPalette::Button, color("raised"));
    palette.setColor(QPalette::ButtonText, color("text"));
    palette.setColor(QPalette::Highlight, color("accent"));
    palette.setColor(QPalette::HighlightedText, color("onAccent"));
    palette.setColor(QPalette::Light, color("hover"));
    palette.setColor(QPalette::Midlight, color("raised"));
    palette.setColor(QPalette::Mid, color("outline"));
    palette.setColor(QPalette::Dark, color("border"));
    palette.setColor(QPalette::Shadow, color("border"));
    palette.setColor(QPalette::PlaceholderText, color("textDim"));
    palette.setColor(QPalette::ToolTipBase, color("raised"));
    palette.setColor(QPalette::ToolTipText, color("text"));
    for (QPalette::ColorRole role : {QPalette::Text, QPalette::ButtonText, QPalette::WindowText})
        palette.setColor(QPalette::Disabled, role, color("textDim"));
    app.setPalette(palette);
    app.setStyleSheet(out);
    return true;
}

QIcon icon(QString const& resources, QString const& name)
{
    QString const path = resources + QStringLiteral("/icons/") + name + QStringLiteral(".svg");
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QIcon();
    QByteArray svg = file.readAll();
    // Only the neutral outline changes on light surfaces; keep the coloured details.
    QPalette const palette = QApplication::palette();
    if (palette.window().color().lightness() > palette.windowText().color().lightness())
        svg.replace("#d6d8dc", palette.windowText().color().name().toLatin1());
    QSvgRenderer renderer(svg);
    if (!renderer.isValid())
        return QIcon();
    QIcon icon;
    for (int size : {20, 40}) {
        QPixmap normal(size, size);
        normal.fill(Qt::transparent);
        QPainter painter(&normal);
        renderer.render(&painter, QRectF(0, 0, size, size));
        painter.end();
        // Greyed out: the same drawing, faint.
        QPixmap disabled(size, size);
        disabled.fill(Qt::transparent);
        QPainter faint(&disabled);
        faint.setOpacity(0.3);
        faint.drawPixmap(0, 0, normal);
        faint.end();
        icon.addPixmap(normal, QIcon::Normal);
        icon.addPixmap(normal, QIcon::Active);
        icon.addPixmap(normal, QIcon::Selected);
        icon.addPixmap(disabled, QIcon::Disabled);
    }
    return icon;
}

}
