// Eclipse - the Timeline painted: the ruler and the layer headers; a symbol's sound.
#include "animation/ui/timeline/Timeline.h"
#include "animation/ui/timeline/TimelineHeaderLayout.h"
#include "animation/ui/timeline/TimelinePaintSpace.h"
#include "animation/ui/timeline/TimelinePlaybackRange.h"
#include "animation/ui/timeline/TimelineRulerBracket.h"
#include "actions/theme/InterfaceColours.h"

#include <QPainter>
#include <QPalette>

#include <functional>

#include "audio/sound/Sound.h"
#include "model/document/Commands.h"
#include <QScrollBar>
#include "animation/ui/timeline/TimelinePaintHeadersShared.h"

using namespace timeline_paint_headers_shared;

namespace {
QFont rulerNumberFont(QFont font)
{
    font.setPixelSize(12);
    font.setWeight(QFont::DemiBold);
    return font;
}
}

// The ruler: frame numbers, markers, the onion skin, the playback range, the scene's ends, the playhead.
void Timeline::paintRuler(QPainter& p, TimelinePaintSpace const& space)
{
    [[maybe_unused]] auto const& [scene, w, h, sx, sy, cw, frames, sceneEndX, firstFrame, lastFrame, bg, rowA, rowB, line, text, dim, exposed, exposedCurrent, currentRow, playhead, headerBg] = space;
    int const header = headerWidth();
    if (w <= header)
        return;
    p.save();
    p.setClipRect(header, 0, w - header, h);
    QPalette const colours = palette();
    QColor const ink = colours.text().color(), base = colours.base().color();
    bool const light = base.lightness() > ink.lightness();
    QColor const scenePaper = light ? base : colours.alternateBase().color();
    QColor const tailPaper = light ? mixed(base, ink, 0.14) : base;
    QColor const sceneInk = light ? ink : ink.lighter(114);
    QColor const tailInk = mixed(tailPaper, ink, 0.82);
    p.fillRect(header, 0, w - header, kRulerHeight, tailPaper);
    if (sceneEndX > header)
        p.fillRect(header, 0, std::min(w, sceneEndX) - header, kRulerHeight, scenePaper);
    p.setFont(rulerNumberFont(font()));
    int const step = cw >= 14 ? 5 : cw >= 7 ? 10 : 20;
    int const numberWidth = step * cw - 2;
    int const lastTick = (sx + w - header) / cw;
    for (int f = firstFrame; f <= lastTick; ++f) {
        int const x = header + f * cw - sx;
        bool const inScene = f < frames;
        bool const major = (f + 1) % step == 0;
        if (cw < 6 && !major && (f + 1) % 2)
            continue;  // too close together: every other one
        QColor const paper = inScene ? scenePaper : tailPaper;
        QColor const numberInk = inScene ? sceneInk : tailInk;
        p.setPen(mixed(paper, numberInk, major ? 0.68 : 0.42));
        p.drawLine(x + cw / 2, major ? kRulerHeight - 7 : kRulerHeight - 4, x + cw / 2, kRulerHeight - 2);
        if (major) {
            p.setPen(numberInk);
            p.drawText(QRect(x + cw / 2 - numberWidth / 2, 0, numberWidth, kRulerHeight - 7),
                       Qt::AlignCenter, QString::number(f + 1));
        }
    }
    // Put the playhead behind the marker, playback and onion controls, away from the number row.
    int const px = header + m_frame * cw - sx;
    QColor tint = playhead;
    tint.setAlpha(75);
    p.fillRect(px, kRulerHeight - 7, std::max(2, cw - 1), 7, tint);
    p.fillRect(px, kRulerHeight - 2, std::max(2, cw - 1), 2, playhead);
    p.setPen(playhead);
    p.drawLine(px + cw / 2, kRulerHeight, px + cw / 2, h);
    // Scene markers: a band of their colour along the top, and the name where there is room.
    for (int i = 0; i < scene.markers.size(); ++i) {
        QRect const band = markerRect(i);
        p.fillRect(band, scene.markers[i].color);
        p.fillRect(band.x(), 0, 1, kRulerHeight - 2, scene.markers[i].color);
        // Its name, on a tag of its colour, as far as the marker reaches.
        QString const& name = scene.markers[i].name;
        if (!name.isEmpty() && band.right() > header) {
            QFont tiny = p.font();
            tiny.setPixelSize(9);
            p.save();
            p.setFont(tiny);
            QFontMetrics const metrics(tiny);
            int const room = std::max(band.width() - 2, 0);
            QString const shown = metrics.elidedText(name, Qt::ElideRight, std::max(room - 4, 0));
            if (!shown.isEmpty() && room >= 12) {
                QRect const tag(band.x() + 1, 5, std::min(metrics.horizontalAdvance(shown) + 5, room), 11);
                p.setClipRect(QRect(header, 0, w - header, kRulerHeight));
                p.fillRect(tag, scene.markers[i].color);
                p.setPen(scene.markers[i].color.lightness() > 140 ? QColor(20, 20, 20) : QColor(245, 245, 245));
                p.drawText(tag.adjusted(2, 0, -1, 0), Qt::AlignVCenter | Qt::AlignLeft, shown);
            }
            p.restore();
        }
    }
    // The onion skin: a blue bar along the foot of the ruler over the frames it reaches, a handle at each end.
    if (m_onionOn) {
        QColor const onion = InterfaceColours::get("timelineOnionSkin");
        QRect const before = onionHandleRect(true), after = onionHandleRect(false);
        p.save();
        p.setClipRect(QRect(header, 0, w - header, kRulerHeight));
        p.fillRect(QRect(before.center().x(), kRulerHeight - 4, after.center().x() - before.center().x(), 2), onion);
        p.fillRect(before, onion);
        p.fillRect(after, onion);
        p.restore();
    }
    // A broken line distinguishes the playback interval from the solid onion range.
    if (auto const range = timeline_playback_range::brackets(m_playStart, m_playStop, scene.frameCount(), header - sx, cw)) {
        QColor const rangeInk = light ? QColor(25, 109, 125) : QColor(60, 190, 205);
        constexpr int dash = 4, period = 8;
        int const visibleLeft = std::max(header, range->left);
        int const visibleRight = std::min(w, range->right);
        // Keep the dash phase tied to the frames, without visiting the off-screen part.
        for (int x = visibleLeft - (visibleLeft - range->left) % period; visibleLeft < visibleRight && x < visibleRight; x += period)
            p.fillRect(x, kRulerHeight - 3, std::min(dash, range->right - x), 2, rangeInk);
        p.fillRect(range->startPost(kRulerHeight), rangeInk);
        p.fillRect(range->stopPost(kRulerHeight), rangeInk);
    }
    // The start and the end of the scene: a red bracket each.  The one at the end can be dragged.
    auto bracket = [&](int x, bool end) {
        for (auto const& part : timeline_ruler_bracket::ink(x, kRulerHeight, end))
            p.fillRect(part, playhead);
    };
    bracket(header - sx + 1, false);
    if (m_showSceneEnd)
        bracket(sceneEndX, true);
    p.restore();
}

// The layer headers: the switches, names, parameters, and where a dragged layer would go.
void Timeline::paintHeaders(QPainter& p, TimelinePaintSpace const& space)
{
    [[maybe_unused]] auto const& [scene, w, h, sx, sy, cw, frames, sceneEndX, firstFrame, lastFrame, bg, rowA, rowB, line, text, dim, exposed, exposedCurrent, currentRow, playhead, headerBg] = space;
    int const header = headerWidth();
    int const values = parameterWidth();
    int const nameEnd = header - values;
    timeline_header_layout::Layout const layout{w, kSwitchWidth, kSwitches};
    int const nameStart = layout.nameStart();
    bool const compact = compactHeader();
    p.setFont(font());
    p.fillRect(0, 0, header, h, headerBg);
    p.setRenderHint(QPainter::Antialiasing, true);
    // The pictures of the four switches, for the row over the layers and for each layer.
    auto eye = [&](QRect const& r, bool on) {
        QPointF const c = QRectF(r).center();
        p.setPen(QPen(on ? text : dim, 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, 5.0, 3.2);
        if (on) {
            p.setPen(Qt::NoPen);
            p.setBrush(text);
            p.drawEllipse(c, 1.8, 1.8);
        }
    };
    auto soloMark = [&](QRect const& r, bool on) {
        QPointF const c = QRectF(r).center();
        p.setPen(QPen(on ? QColor(250, 205, 70) : dim, 1.2));
        p.setBrush(on ? QColor(250, 205, 70) : QColor(Qt::transparent));
        p.drawEllipse(c, 3.6, 3.6);
    };
    auto padlock = [&](QRect const& r, bool on) {
        QPointF const c = QRectF(r).center();
        QColor const colour = on ? QColor(240, 150, 60) : dim;
        p.setPen(QPen(colour, 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(c.x() - 2.6, c.y() - 5.5, 5.2, 7.0), 0, 180 * 16);
        p.setBrush(on ? colour : QColor(Qt::transparent));
        p.drawRect(QRectF(c.x() - 4.0, c.y() - 1.5, 8.0, 6.0));
    };
    auto onionMark = [&](QRect const& r, bool on) {
        // Two sheets, one behind the other.
        QPointF const c = QRectF(r).center();
        QColor const colour = on ? QColor(120, 200, 150) : dim;
        p.setPen(QPen(colour, 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(c.x() - 4.5, c.y() - 4.5, 6, 6));
        p.setBrush(on ? colour : QColor(Qt::transparent));
        p.drawRect(QRectF(c.x() - 1.5, c.y() - 1.5, 6, 6));
    };
    auto swatch = [&](QRect const& r, QColor const& colour) {
        QPointF const c = QRectF(r).center();
        p.setPen(QPen(QColor(30, 30, 30), 1));
        p.setBrush(colour);
        p.drawRect(QRectF(c.x() - 4.5, c.y() - 4.5, 9, 9));
    };

    // The row over the layers: the same four, acting on every layer; then the names.
    {
        bool allLocked = !scene.layers.isEmpty(), anySolo = false, anyOnion = false;
        for (Layer const& l : scene.layers) {
            allLocked = allLocked && l.locked;
            anySolo = anySolo || l.solo;
            anyOnion = anyOnion || l.onion;
        }
        eye(layout.switchRect(Enable, 0, kRulerHeight), true);
        soloMark(layout.switchRect(Solo, 0, kRulerHeight), anySolo);
        padlock(layout.switchRect(Lock, 0, kRulerHeight), allLocked);
        onionMark(layout.switchRect(Onion, 0, kRulerHeight), anyOnion);
        swatch(layout.switchRect(Colour, 0, kRulerHeight), QColor(235, 235, 235));
        p.setPen(dim);
        QFont label = font();
        label.setPointSizeF(std::max(6.5, label.pointSizeF() - 1.0));
        p.setFont(label);
        int const layersX = nameStart + 14;
        QString const layers = tr("Layers");
        int const layersWidth = std::min(80, p.fontMetrics().horizontalAdvance(layers));
        int const valueCaption = std::max(nameEnd + 6, headerButtonRect(AddPeg).right() + 6);
        if (valueCaption < header)
            p.drawText(QRect(valueCaption, 0, header - valueCaption, kRulerHeight), Qt::AlignVCenter | Qt::AlignLeft,
                       compact ? p.fontMetrics().elidedText(tr("Parameters"), Qt::ElideRight, header - valueCaption) : tr("Parameters"));
        // Keep the number in the fixed header, without covering the layer buttons or ruler controls.
        QString const number = QString::number(m_frame + 1);
        QFont const numberFont = rulerNumberFont(font());
        QFontMetrics const badgeFont(numberFont, p.device());
        constexpr int badgePadding = 14;
        int const badgeRight = std::min(w - 4, headerButtonRect(AddLayer).left() - 6);
        int const afterLayers = layersX + layersWidth + 7;
        bool const showLayers = !compact || afterLayers + badgeFont.horizontalAdvance(number) + badgePadding <= badgeRight;
        if (showLayers)
            p.drawText(QRect(layersX, 0, 80, kRulerHeight), Qt::AlignVCenter | Qt::AlignLeft, layers);
        int const badgeLeft = showLayers ? afterLayers : nameStart + 4;
        p.setFont(numberFont);
        QString current = tr("Frame %1").arg(number);
        if (badgeFont.horizontalAdvance(current) + badgePadding > badgeRight - badgeLeft)
            current = number;
        int const currentWidth = badgeFont.horizontalAdvance(current);
        bool const tight = compact && currentWidth + badgePadding > badgeRight - badgeLeft;
        int const badgeWidth = currentWidth + (tight ? 11 : badgePadding);
        if (badgeWidth <= badgeRight - badgeLeft) {
            QRect const badge(badgeRight - badgeWidth, 2, badgeWidth, kRulerHeight - 4);
            QPalette const colours = palette();
            p.setPen(Qt::NoPen);
            p.setBrush(colours.base());
            p.drawRect(badge);
            p.fillRect(badge.x() + 3, badge.y() + 3, 2, badge.height() - 6, playhead);
            p.setPen(colours.text().color());
            p.drawText(badge.adjusted(tight ? 7 : 8, 0, tight ? -3 : -5, 0), Qt::AlignCenter, current);
        }
        p.setFont(font());
        // + (add a layer), - (delete), and a peg.
        p.setPen(QPen(text, 1.6));
        QPointF const add = QRectF(headerButtonRect(AddLayer)).center();
        p.drawLine(add + QPointF(-4.5, 0), add + QPointF(4.5, 0));
        p.drawLine(add + QPointF(0, -4.5), add + QPointF(0, 4.5));
        QPointF const del = QRectF(headerButtonRect(DeleteLayer)).center();
        p.drawLine(del + QPointF(-4.5, 0), del + QPointF(4.5, 0));
        QPointF const peg = QRectF(headerButtonRect(AddPeg)).center();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 190, 70));
        p.drawPolygon(QPolygonF({peg + QPointF(-5, -4), peg + QPointF(5, -4), peg + QPointF(0, 5)}));
    }

    p.save();
    p.setClipRect(0, kRulerHeight, header, h - kRulerHeight);
    for (int row = 0; row < m_rows.size(); ++row) {
        int const layerIndex = m_rows[row];
        Layer const& layer = scene.layers[layerIndex];
        int const y = kRulerHeight + rowTop(row) - sy;
        int const rh = rowHeight(row);
        if (y + rh < kRulerHeight || y > h)
            continue;
        if (isParamRow(row)) {
            // The row of a parameter: its name, set in under the layer, and its value on this frame.
            Parameter const which = Parameter(m_params[row]);
            p.fillRect(0, y, header, kRowHeight, InterfaceColours::either(QColor(29, 31, 36), QColor(244, 244, 244)));
            p.setPen(dim);
            // Parameter rows have no layer switches; use that spare room to keep their labels readable.
            int const nameLeft = indentOf(layerIndex) + (compact ? nameStart - kSwitches / 2 + 5 : nameStart + 40);
            int const labelWidth = nameEnd - nameLeft - 4;
            QString const name = rowName(layerIndex, which);
            p.drawText(QRect(nameLeft, y, labelWidth, kRowHeight), Qt::AlignVCenter | Qt::AlignLeft,
                       compact ? p.fontMetrics().elidedText(name, Qt::ElideRight, labelWidth) : name);
            QRect const box = parameterValueRect(layerIndex, which);
            p.setRenderHint(QPainter::Antialiasing, false);
            p.fillRect(box, InterfaceColours::either(QColor(20, 21, 26), QColor(255, 255, 255)));
            if (int const by = drivenBy(layerIndex, which); by >= 0) {
                // Following another layer: its value, and whose it is.
                p.setPen(InterfaceColours::either(QColor(120, 190, 255), QColor(25, 109, 125)));
                p.drawText(box.adjusted(4, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft,
                           parameterText(layerIndex, which) + QStringLiteral("  \u2190 ") + scene.layers[by].name);
            } else {
                bool keyed = layer.keyIndex(m_frame) >= 0;
                if (isControllerRow(which) && m_params[row] - kControllerRows < scene.controllers.size()) {
                    Scene::Controller const& c = scene.controllers[m_params[row] - kControllerRows];
                    keyed = c.point ? c.pointKeys.contains(m_frame) : c.keys.contains(m_frame);
                }
                p.setPen(keyed ? InterfaceColours::either(QColor(255, 190, 70), QColor(150, 92, 0)) : text);
                p.drawText(box.adjusted(4, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, parameterText(layerIndex, which));
            }
            p.setPen(line);
            p.drawLine(0, y + kRowHeight - 1, header, y + kRowHeight - 1);
            p.setRenderHint(QPainter::Antialiasing, true);
            continue;
        }
        if (layerIndex == m_layer)
            p.fillRect(0, y, header, rh, currentRow);
        else if (m_extraLayers.contains(layerIndex)
                 || (m_extentRow >= 0 && row >= std::min(rowOfLayer(m_layer), m_extentRow) && row <= std::max(rowOfLayer(m_layer), m_extentRow)))
            p.fillRect(0, y, header, rh, mixed(headerBg, QColor(42, 155, 176), 0.45));
        eye(switchRect(layerIndex, Enable), layer.visible);
        soloMark(switchRect(layerIndex, Solo), layer.solo);
        padlock(switchRect(layerIndex, Lock), layer.locked);
        if (layer.holdsDrawings())
            onionMark(switchRect(layerIndex, Onion), layer.onion);
        swatch(switchRect(layerIndex, Colour), layer.trackColor.isValid() ? layer.trackColor : QColor(120, 120, 120));

        int const indent = indentOf(layerIndex);
        int textX = nameStart + indent;
        if (scene.hasChildren(layerIndex)) {
            QPointF const c(textX + 5.5, y + kRowHeight / 2.0);
            p.setPen(Qt::NoPen);
            p.setBrush(text);
            if (layer.collapsed)
                p.drawPolygon(QPolygonF({c + QPointF(-2.5, -4), c + QPointF(3, 0), c + QPointF(-2.5, 4)}));
            else
                p.drawPolygon(QPolygonF({c + QPointF(-4, -2.5), c + QPointF(4, -2.5), c + QPointF(0, 3)}));
        }
        textX += compact ? 12 : 13;
        int const iy = y + (kRowHeight - 24) / 2;  // the little pictures were drawn for a 24 pixel row
        if (layer.kind == Layer::Sound) {
            // A little loudspeaker.
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(120, 200, 150));
            QPolygonF speaker;
            speaker << QPointF(textX, iy + 10) << QPointF(textX + 4, iy + 10) << QPointF(textX + 9, iy + 6) << QPointF(textX + 9, iy + 18)
                    << QPointF(textX + 4, iy + 14) << QPointF(textX, iy + 14);
            p.drawPolygon(speaker);
        } else if (layer.kind == Layer::Camera) {
            // A little camera: a body and a lens.
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(111, 168, 232));
            p.drawRect(textX, iy + 8, 7, 8);
            QPolygonF lens;
            lens << QPointF(textX + 7, iy + 12) << QPointF(textX + 11, iy + 8) << QPointF(textX + 11, iy + 16);
            p.drawPolygon(lens);
        } else if (layer.kind == Layer::Peg) {
            QPolygonF mark;
            mark << QPointF(textX, iy + 7) << QPointF(textX + 9, iy + 7) << QPointF(textX + 4.5, iy + 16);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 190, 70));
            p.drawPolygon(mark);
        } else if (layer.kind == Layer::ColourCard) {
            // A card of its colour.
            p.setPen(QPen(QColor(30, 30, 30), 1));
            p.setBrush(layer.cardColor);
            p.drawRect(QRectF(textX + 0.5, iy + 7.5, 10, 9));
        } else if (layer.kind == Layer::Group) {
            // A folder.
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(200, 180, 120));
            p.drawRect(QRectF(textX, iy + 7, 5, 2));
            p.drawRect(QRectF(textX, iy + 9, 11, 7.5));
        } else if (layer.kind == Layer::Bone) {
            // A bone: a kite on its side.
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(120, 220, 235));
            p.drawPolygon(QPolygonF({QPointF(textX, iy + 12), QPointF(textX + 2.5, iy + 8.5), QPointF(textX + 11, iy + 12), QPointF(textX + 2.5, iy + 15.5)}));
        } else if (layer.kind == Layer::Quadmap) {
            // Four corners pulled out of square.
            p.setPen(QPen(QColor(120, 220, 235), 1.3));
            p.setBrush(Qt::NoBrush);
            p.drawPolygon(QPolygonF({QPointF(textX + 1, iy + 8), QPointF(textX + 10, iy + 9.5), QPointF(textX + 8.5, iy + 16), QPointF(textX, iy + 14)}));
        } else if (layer.showsSymbol()) {
            // A layer that shows a symbol: a box with something in it.
            p.setPen(QPen(QColor(190, 150, 240), 1.3));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(textX + 0.5, iy + 7.5, 9, 9));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(190, 150, 240));
            p.drawEllipse(QPointF(textX + 5.0, iy + 12.0), 2.2, 2.2);
        } else {
            // A drawing layer: a sheet with a stroke on it.
            p.setPen(QPen(QColor(200, 200, 200), 1));
            p.setBrush(QColor(236, 236, 236));
            p.drawRect(QRectF(textX + 0.5, iy + 7.5, 9, 9));
            p.setPen(QPen(QColor(214, 80, 60), 1.4));
            p.drawLine(QPointF(textX + 2.5, iy + 14), QPointF(textX + 7.5, iy + 10));
        }
        textX += compact ? 13 : 15;
        // The + that opens the parameters of the layer (a - once they are open).
        bool const showToggle = hasParameters(layerIndex);
        if (showToggle) {
            QRectF const box = QRectF(parameterToggleRect(layerIndex)).adjusted(2.5, 2.5, -2.5, -2.5);
            QPointF const c = box.center();
            p.setPen(QPen(dim, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRect(box);
            p.setPen(QPen(text, 1.2));
            p.drawLine(c + QPointF(-2.5, 0), c + QPointF(2.5, 0));
            if (!parametersShown(layerIndex))
                p.drawLine(c + QPointF(0, -2.5), c + QPointF(0, 2.5));
        }
        int nameRight = nameEnd - (compact ? (showToggle ? 19 : 4) : 22);
        if (layer.tagged) {
            // A tagged layer: a small flag in the corner of its name.
            int const flag = nameEnd - (compact ? 26 : 30);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(240, 200, 60));
            p.drawPolygon(QPolygonF({QPointF(flag, y + 2), QPointF(flag + 7, y + 2), QPointF(flag + 7, y + 9)}));
            p.setBrush(Qt::NoBrush);
            if (compact)
                nameRight = std::min(nameRight, flag - 3);
        }
        if (QRect const mark = syncMarkRect(layerIndex); !mark.isNull()) {
            if (compact)
                nameRight = std::min(nameRight, mark.left() - 2);
            // A synced layer: two links of a chain, in the colour of the layers it keeps time with.
            p.setRenderHint(QPainter::Antialiasing, true);
            // (A clone: the links are filled.)
            QColor const colour = layer.cloneGroup != 0 ? syncColour(layer.cloneGroup + 3) : syncColour(layer.syncGroup);
            p.setPen(QPen(colour, 1.6));
            p.setBrush(layer.cloneGroup != 0 ? QBrush(colour) : QBrush(Qt::NoBrush));
            p.drawRoundedRect(QRectF(mark.left() + 0.5, mark.top() + 0.5, 8, 7), 3.5, 3.5);
            p.drawRoundedRect(QRectF(mark.left() + 5.5, mark.top() + 0.5, 8, 7), 3.5, 3.5);
            p.setRenderHint(QPainter::Antialiasing, false);
        }
        p.setPen(!layer.visible ? dim : layer.locked ? QColor(190, 170, 150) : text);
        int const nameWidth = std::max(0, nameRight - textX);
        p.drawText(QRect(textX, y, nameWidth, kRowHeight), Qt::AlignVCenter | Qt::AlignLeft,
                   p.fontMetrics().elidedText(layer.name, Qt::ElideRight, nameWidth));
        // Parameters: what the layer shows on the current frame.
        QString value;
        if (layer.holdsDrawings()) {
            int const drawing = layer.drawingAt(m_frame);
            value = drawing == Layer::kNoDrawing ? QString() : layer.drawingLabel(drawing);
        } else if (layer.kind == Layer::Sound) {
            value = QString::number(layer.soundStart + 1);
        } else if (!layer.keys.isEmpty()) {
            value = QString::number(layer.keys.size());
        }
        p.setPen(dim);
        p.drawText(QRect(nameEnd + 6, y, values - 10, kRowHeight), Qt::AlignVCenter | Qt::AlignLeft, value);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setPen(line);
        p.drawLine(0, y + rh - 1, header, y + rh - 1);
        p.setRenderHint(QPainter::Antialiasing, true);
    }
    p.setRenderHint(QPainter::Antialiasing, false);
    // Where a dragged layer would go.
    if (m_dragging && m_drop != DropNone && m_dropLayer >= 0 && rowOfLayer(m_dropLayer) >= 0) {
        int const y = kRulerHeight + rowTop(rowOfLayer(m_dropLayer)) - sy;
        int const rh = rowHeight(rowOfLayer(m_dropLayer));
        QColor const mark(64, 156, 255);
        if (m_drop == DropOnto) {
            p.setPen(QPen(mark, 2));
            p.setBrush(Qt::NoBrush);
            p.drawRect(nameStart, y + 1, nameEnd - nameStart - 3, rh - 3);
        } else {
            int const edge = m_drop == DropAbove ? y : y + rh - 1;
            p.fillRect(0, edge - 1, header, 3, mark);
        }
    }
    p.restore();
    p.setPen(line);
    p.drawLine(header - 1, 0, header - 1, h);
    p.drawLine(nameEnd, headerButtonRect(AddPeg).right() >= nameEnd ? kRulerHeight : 0, nameEnd, h);
    p.drawLine(0, kRulerHeight - 1, w, kRulerHeight - 1);
}

std::shared_ptr<SoundData> Timeline::symbolSound(int l) const
{
    Scene const& scene = m_document->scene();
    if (l < 0 || l >= scene.layers.size() || !scene.layers[l].showsSymbol())
        return nullptr;
    Layer const& layer = scene.layers[l];
    // What the sound depends on: the layer's frames, and the sounds and frames inside the symbol (and the symbols in it).
    quint64 key = qHash(layer.cells) ^ (quint64(scene.frameCount()) << 32) ^ quint64(layer.visible) ^ qHash(scene.fps);
    bool any = false;
    std::function<void(int, int)> look = [&](int symbolId, int depth) {
        Scene::Symbol const* const symbol = scene.findSymbol(symbolId);
        if (!symbol || depth > Scene::kSymbolDepth)
            return;
        key = key * 1099511628211ull ^ quint64(symbolId);
        for (Layer const& inner : symbol->layers) {
            if (inner.kind == Layer::Sound) {
                any = true;
                key = key * 1099511628211ull ^ qHash(inner.soundFile) ^ qHash(inner.soundClips.size()) ^ qHash(inner.soundEffects.size()) ^ quint64(inner.soundStart) * 31u ^ quint64(inner.visible) ^ qHash(inner.soundFrames);
            } else if (inner.showsSymbol()) {
                key = key * 1099511628211ull ^ qHash(inner.cells);
                look(inner.symbolId, depth + 1);
            }
        }
    };
    look(layer.symbolId, 0);
    if (!any)
        return nullptr;
    auto const found = m_symbolSounds.constFind(layer.id);
    if (found != m_symbolSounds.constEnd() && found->first == key)
        return found->second;
    // The scene with that layer alone, mixed.
    Scene alone = scene;
    alone.layers = {layer};
    alone.layers[0].parent = 0;
    auto made = std::make_shared<SoundData>();
    made->samples = Sound::mix(alone);
    std::shared_ptr<SoundData> const sound = made->samples.isEmpty() ? nullptr : made;
    m_symbolSounds.insert(layer.id, qMakePair(key, sound));
    return sound;
}
