// Eclipse - the Camera view: the pen pressed - what each tool starts.
#include "canvas/Canvas.h"
#include "canvas/CanvasShiftTraceShared.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "model/document/Commands.h"

void Canvas::penDown(QPointF widgetPos, float pressure, bool panning, Qt::KeyboardModifiers modifiers)
{
    static QVector<Tool> const looking = {Hand, Zoom, RotateView, Transform, IK, Rigging, Dropper, Morphing, SplineOffset, Turn3D, Reposition, StaticCamera};
    Scene const& scene = m_document->scene();
    if (m_drawingPressGuard && !panning && !m_spaceDown && !m_bending
        && canEditDrawing() && scene.layers[m_layer].visible) {
        Tool const tool = m_leader && m_tabletTool < 0 ? m_leader->m_tool : m_tool;
        bool const artStroke = tool == Pencil || tool == Brush || tool == Eraser || tool == Line || tool == Rectangle;
        // Ask the host before a rejected art press can bake an interpolated drawing.
        // A direct guide handle still has its existing meaning, not a stroke.
        if ((tool == Text || tool == Paint || (artStroke && guideHandleAt(widgetPos) < 0)) && !m_drawingPressGuard(tool))
            return;
    }
    if (!panning && !m_spaceDown && !m_playing && !m_morphMacro && !looking.contains(m_tool)
        && m_layer >= 0 && m_layer < scene.layers.size() && !scene.layers[m_layer].locked
        && scene.layers[m_layer].holdsDrawings() && scene.layers[m_layer].morphing(m_frame)
        // Do not bake a refused hidden-layer press. Keep the early Pivot, Trace and guide paths.
        && (scene.layers[m_layer].visible || m_tool == DrawingPivot || m_tool == ShiftTrace || guideHandleAt(widgetPos) >= 0
            || (m_tool == Select && handleAt(widgetPos) == NoHandle && lineGuideAt(widgetPos) >= 0))
        && (m_tool != ShiftTrace || canvas_shift_trace::mayHaveReferenceAfterMorph(*this, scene))) {
        m_document->beginMacro(tr("Draw on Morphing"));
        m_morphMacro = true;
        if (m_document->convertMorph(m_layer, m_frame))
            emit message(tr("The morphing's frames in between were made drawings of their own, to draw on."));
    }
    penDownTool(widgetPos, pressure, panning, modifiers);
    if (m_drag == DragNone)
        closeMorphMacro();
}

void Canvas::closeMorphMacro()
{
    if (m_morphMacro) {
        m_morphMacro = false;
        m_document->endMacro();
    }
}

void Canvas::penDownTool(QPointF widgetPos, float pressure, bool panning, Qt::KeyboardModifiers modifiers)
{
    if (m_leader)
        followSettings(*m_leader);
    m_lastWidgetPos = widgetPos;
    if (m_bending) {
        bendLine(toLayer(widgetPos));
        if (m_lineMode == LineSCurve && !m_bendTail) {
            m_bendFirst = m_stroke.points.first().out;
            m_bendTail = true;
        } else {
            m_bending = false;
            m_drag = DragNone;
            keepShape();
        }
        update();
        return;
    }
    // Override Zoom In and Out: Ctrl or Alt held with the space bar, a click zooms whatever the tool.
    if (m_spaceDown && (modifiers & (Qt::ControlModifier | Qt::AltModifier))) {
        zoomAt(widgetPos, modifiers & Qt::AltModifier ? 1.0 / 1.5 : 1.5);
        return;
    }
    if (panning || m_spaceDown || m_tool == Hand) {
        m_drag = DragPan;
        updateCursor();
        return;
    }
    if (m_tool == Zoom) {
        zoomToolDown(widgetPos, modifiers);
        return;
    }
    if (m_tool == ShiftTrace) {
        traceDown(widgetPos, modifiers);
        return;
    }
    if (m_tool == Turn3D) {
        Scene const& scene = m_document->scene();
        if (m_layer >= 0 && m_layer < scene.layers.size() && !m_drawingView && !scene.layers[m_layer].locked) {
            m_poseStart = m_dragPose = scene.layers[m_layer].poseAt(m_frame);
            m_turnFrom = widgetPos;
            m_drag = DragPoseTurn;
        }
        return;
    }
    if (m_tool == StaticCamera) {
        if (m_drawingView || m_document->scene().cameraIndex() < 0) {
            emit message(tr("Static Camera Transform moves the camera the Camera view looks through: the scene has none."));
            return;
        }
        m_drag = DragStaticCamera;
        m_staticCameraDepth = modifiers & Qt::AltModifier;
        m_splineFrom = m_splineNow = widgetPos;
        return;
    }
    if (m_tool == SplineOffset) {
        Scene const& scene = m_document->scene();
        if (m_layer >= 0 && m_layer < scene.layers.size() && !scene.layers[m_layer].keys.isEmpty()) {
            m_drag = DragSplineOffset;
            m_splineFrom = m_splineNow = widgetPos;
        } else {
            emit message(tr("Spline Offset moves the motion path of a layer that has keyframes."));
        }
        return;
    }
    if (m_tool == RotateView) {
        m_drag = DragRotateView;
        return;
    }
    if (m_playing)
        return;
    Scene const& scene = m_document->scene();
    if (m_layer < 0 || m_layer >= scene.layers.size())
        return;
    if (m_tool == Dropper) {
        if (m_dropperTexture)
            takeTextureAt(widgetPos);
        else
            pickColourAt(widgetPos);
        return;
    }
    // A control point of the motion path, taken hold of with the Transform tool: it is picked, and dragged.
    if (m_tool == Transform && (m_showControl || m_tx.controlPointsOnSelected) && !m_drawingView) {
        int key = -1, control = -1;
        if (controlPointAt(widgetPos, &key, &control)) {
            pickControlPoint(key, control);
            m_cpDragPos = m_cpPressPos = widgetPos;
            m_cpMoved = false;
            m_cpDepth = modifiers & Qt::AltModifier;
            m_drag = DragControlPoint;
            return;
        }
    }
    if (scene.layers[m_layer].showsSymbol() && m_tool != Transform && m_tool != IK && m_tool != Rigging) {
        emit message(tr("This layer shows a symbol: its artwork is changed in the symbol itself (Edit > Edit Symbol), or after Expand Symbol."));
        return;
    }
    // A point of the guide in use, taken hold of with a drawing tool: it is dragged.
    if (int const point = guideHandleAt(widgetPos); point >= 0) {
        m_guideEdit = scene.guides;
        m_guidePoint = point;
        m_drag = DragGuide;
        return;
    }
    // A plain guide, taken hold of with the Select tool where there is nothing else to pick: it is dragged.
    if (m_tool == Select && handleAt(widgetPos) == NoHandle) {
        if (int const line = lineGuideAt(widgetPos); line >= 0) {
            QPointF const p = toLayer(widgetPos);
            bool taken = hasSelection() && selectionBounds().contains(p);
            if (Drawing const* const d = currentDrawing()) {
                for (Stroke const& stroke : d->strokes)
                    taken = taken || stroke.hit(p, 4.0 / m_zoom);
                for (Fill const& fill : d->fills)
                    taken = taken || fill.contains(p);
            }
            if (!taken) {
                m_guideEdit = scene.guides;
                m_guideLine = line;
                m_drag = DragGuide;
                return;
            }
        }
    }
    beginGuidedStroke(widgetPos);
    if (m_tool == Transform) {
        transformDown(widgetPos, modifiers);
        update();
        return;
    }
    if (m_tool == DrawingPivot) {
        drawingPivotDown(widgetPos);
        return;
    }
    if (m_tool == IK) {
        ikDown(widgetPos);
        update();
        return;
    }
    if (!scene.layers[m_layer].holdsDrawings()) {
        Layer::Kind const kind = scene.layers[m_layer].kind;
        bool const noDrawing = std::none_of(scene.layers.cbegin(), scene.layers.cend(),
            [](Layer const& layer) { return layer.holdsDrawings(); });
        QString reason;
        if (noDrawing) {
            reason = kind == Layer::Camera
                ? tr("No drawing layer here. Add one with Insert > Drawing, or use Transform to move the camera.")
                : kind == Layer::Peg
                ? tr("No drawing layer here. Add one with Insert > Drawing, or use Transform to move the peg.")
                : tr("No drawing layer here. Add one with Insert > Drawing.");
        } else {
            reason = kind == Layer::Sound
                ? tr("A sound layer holds no drawings. Select a drawing layer to draw.")
                : kind == Layer::Camera
                ? tr("The camera holds no drawings. Select a drawing layer to draw, or use the Transform tool to move the camera.")
                : kind == Layer::Peg
                ? tr("A peg holds no drawings. Select a drawing layer to draw, or use the Transform tool to move the peg.")
                : tr("This layer holds no drawings. Select a drawing layer to draw.");
        }
        emit message(reason);
        emit drawingInputRejected(reason);
        return;
    }
    if (!scene.layers[m_layer].visible) {
        emit drawingInputRejected(tr("This layer is hidden. Show it to draw on it."));
        return;
    }
    if (scene.layers[m_layer].locked) {
        QString const reason = tr("This layer is locked. Unlock it to draw on it.");
        emit message(reason);
        emit drawingInputRejected(reason);
        return;
    }
    if (scene.layers[m_layer].morphing(m_frame)) {
        emit message(tr("This frame is in a morphing: its drawing is made from the two either side of it. Draw on one of those, or use Animation > Morphing > Convert Morphing to Drawings."));
        return;
    }
    QPointF const p = toLayer(widgetPos);

    if (m_tool == EditGradient) {
        gradientDown(widgetPos, p);
        return;
    }
    if (m_tool == Stamp) {
        stampAt(p);
        return;
    }
    if (m_tool == Morphing) {
        hintDown(widgetPos, p, modifiers);
        return;
    }
    if (m_tool == PencilEditor) {
        thicknessDown(p, modifiers);
        return;
    }
    if (m_tool == PencilRetouch) {
        if (Drawing const* const d = currentDrawing()) {
            m_eraseArt = *d;
            m_inked = false;
            m_drag = DragRetouch;
            m_dragNow = p;
            // Alt does the other of the pair: thinner for thicker, fainter for more solid, and back.
            m_retouchNow = modifiers & Qt::AltModifier ? (m_retouchMode ^ 1) : m_retouchMode;
            m_singleNow = m_singleStroke != bool(modifiers & Qt::ShiftModifier);
            m_onlyLine = -1;
            retouchAt(p, m_retouchNow);
        }
        return;
    }
    if (m_tool == SmoothEditor) {
        if (Drawing const* const d = currentDrawing()) {
            m_eraseArt = *d;
            m_inked = false;
            m_drag = DragSmooth;
            m_retraced.clear();
            m_singleNow = m_singleStroke != bool(modifiers & Qt::ShiftModifier);
            m_onlyLine = -1;
            smoothAt(p);
        }
        return;
    }
    if (m_tool == RepaintBrush) {
        if (Drawing const* const d = currentDrawing()) {
            m_repaintFrom = *d;
            m_eraseArt = *d;
            m_repaintPath = Stroke();
            m_repaintPath.width = float(std::max(m_brushWidth, 1.0));
            m_inked = false;
            m_drag = DragRepaint;
            m_dragNow = p;
            repaintTo(p, -1.0);
        }
        return;
    }
    if (m_tool == Ink) {
        if (Drawing const* const d = currentDrawing()) {
            m_eraseArt = *d;
            m_inked = false;
            m_inkedNow.clear();
            // Alt turns over and under the other way.
            m_inkOrderNow = (modifiers & Qt::AltModifier) && m_inkOrder != 0 ? 3 - m_inkOrder : m_inkOrder;
            m_drag = DragInk;
            inkAt(p);
        }
        return;
    }
    float const raw = pressure;     // (how hard the pen pressed: the Pencil's opacity, smoothing with pressure)
    if (m_tool == StrokeTool || (m_tool == Pencil && m_pencilMinSize >= 100))
        pressure = 1.0f;  // a pencil line has one thickness (unless it is to follow the pen: a Minimum Size)
    if (m_tool == Rigging) {
        riggingDown(widgetPos, p, modifiers);
    } else if (m_tool == ContourEditor) {
        contourDown(p, modifiers);
        emit pointPicked(pointThickness());
    } else if (m_tool == Text) {
        endText(true);
        // Take up visible, unlocked words in the font they already have.
        int words = -1;
        if (Drawing const* const d = currentDrawing())
            for (int i = int(d->fills.size()) - 1; i >= 0 && words < 0; --i) {
                Fill const& fill = d->fills[i];
                if (!fill.hidden && !fill.locked && !fill.text.isEmpty() && fill.bounds().contains(p))
                    words = i;
            }
        if (words >= 0) {
            Fill const& fill = currentDrawing()->fills[words];
            QFont font;
            if (font.fromString(fill.textFont)) {
                m_textFont = font;
                emit textFontPicked(font);
            }
            m_textAlign = fill.textAlign;
            m_textSpacing = int(std::lround(fill.textSpacing * 100.0));
            m_textKerning = fill.textKerning;
            m_textIndent = int(std::lround(fill.textIndent));
            emit textLayoutPicked(m_textAlign, m_textSpacing, m_textKerning);
            emit textIndentPicked(m_textIndent);
            beginText(layerViewTransform().map(fill.textAt), fill.textAt, fill.text);
            m_textEdit = words;
        } else {
            beginText(widgetPos, p);
        }
    } else if (m_tool == Polyline) {
        if (!m_polyActive) {
            m_polyActive = true;
            m_stroke = Stroke();
            m_stroke.swatch = m_swatch;
            m_stroke.color = scene.resolve(m_swatch, Qt::black);
            m_stroke.width = float(m_brushWidth);
            m_stroke.join = m_join;
            m_stroke.capStart = m_capStart;
            m_stroke.capEnd = m_capEnd;
            textureNewLine(m_stroke);
            setMouseTracking(true);
        } else if (m_stroke.points.size() >= 3 && QLineF(layerViewTransform().map(m_stroke.points.first().pos), widgetPos).length() <= 7) {
            // Back on the first point: the line closes into a shape.
            m_stroke.closed = true;
            finishPolyline(true);
            update();
            return;
        }
        // A click on the point just made adds nothing (the second click of a double click).
        if (m_stroke.points.isEmpty() || QLineF(layerViewTransform().map(m_stroke.points.last().pos), widgetPos).length() > 2) {
            // (With a guide in use, each piece runs one of its ways from the point before.)
            StrokePoint point{endMagnet(snapped(m_stroke.points.isEmpty() ? p : toLayer(guidedFrom(layerViewTransform().map(m_stroke.points.last().pos), widgetPos)))), 1.0f};
            point.corner = m_stroke.curve;      // on a line that bends elsewhere, a point clicked is a corner
            m_stroke.points.push_back(point);
            m_drag = DragPolyHandle;            // dragged on from here, the line bends through it
        }
        m_polyHover = m_stroke.points.isEmpty() ? snapped(p) : m_stroke.points.last().pos;
    } else if (m_tool == Line || m_tool == Rectangle || m_tool == Ellipse || m_tool == CloseGap) {
        m_drag = DragShape;
        m_dragStart = m_tool == Line || m_tool == CloseGap ? endMagnet(snapped(p)) : snapped(p);
        m_stroke = Stroke();
        m_stroke.swatch = m_swatch;
        m_stroke.color = scene.resolve(m_swatch, Qt::black);
        m_stroke.width = m_tool == CloseGap ? 0.0f : float(m_brushWidth);
        m_stroke.join = m_join;
        m_stroke.capStart = m_capStart;
        m_stroke.capEnd = m_capEnd;
        textureNewLine(m_stroke);
        updateShape(snapped(p), modifiers);
    } else if (m_tool == Brush || m_tool == Pencil || m_tool == StrokeTool) {
        m_drag = DragDraw;
        m_stroke = Stroke();
        m_stroke.swatch = m_swatch;
        m_stroke.color = scene.resolve(m_swatch, unlinkedStrokeColour());
        m_stroke.width = m_tool == StrokeTool ? 0.0f : float(tipWidth());
        m_stroke.join = m_join;
        m_stroke.capStart = m_capStart;
        m_stroke.capEnd = m_capEnd;
        textureNewLine(m_stroke);
        StrokePoint first{p, pressure};
        if (m_tool == Pencil && m_pencilMinOpacity < 100)
            first.opacity = float((m_pencilMinOpacity + (100 - m_pencilMinOpacity) * std::clamp(raw, 0.0f, 1.0f)) / 100.0);
        m_stroke.points.push_back(first);
        m_rawPressure = {raw};
        m_stabiliserLine = m_stabiliserPen = p;
    } else if (m_tool == Eraser) {
        m_drag = DragErase;
        if (m_eraserCuts || bitmapNow()) {
            m_stroke = Stroke();
            m_stroke.width = float(m_brushWidth);
            m_stroke.points.push_back({p, pressure});      // (narrower where the pen presses less, with a Minimum Size)
            Drawing const* const under = currentDrawing();
            m_eraseArt = under ? *under : Drawing();
            m_eraseAny = false;
            eraseStretch(0);
            update();
        } else {
            eraseArtAt(p, m_brushWidth / 2.0 * pressure);
        }
    } else if ((m_tool == Paint || m_tool == Unpaint) && bitmapNow()) {
        // On a bitmap layer the bucket fills pixels.
        fillBitmapAt(p, m_tool == Unpaint);
    } else if (isPaintTool(m_tool)) {
        // A click paints what is under it (when the pen lifts); a drag draws round things to paint them all.
        m_drag = DragPaint;
        m_dragLasso = m_lasso != bool(modifiers & Qt::AltModifier);
        m_dragStart = m_dragNow = p;
        m_lassoPath = QPolygonF({p});
    } else if (m_tool == Envelope && envelopeDown(widgetPos)) {
        // A point of the outline round the selection is in hand.
    } else if (selecting()) {
        if (m_tool == Reposition)
            selectAll();        // whatever drawing this is: all of it
        m_dragStart = m_dragNow = p;
        m_dragTransform = QTransform();
        m_dragBounds = selectionBounds();
        m_dragHandle = handleAt(widgetPos);
        bool const shift = modifiers & Qt::ShiftModifier;
        if (m_dragHandle == Rotate) {
            m_drag = DragRotate;
        } else if (m_dragHandle != NoHandle) {
            m_drag = DragScale;
        } else {
            if (m_tool == Reposition) {
                m_drag = hasSelection() ? DragMove : DragNone;      // pressed anywhere, it all moves
            } else if (hasSelection() && !shift && m_dragBounds.contains(p)) {
                m_drag = DragMove;
            } else if (int const piece = m_tool == Select && bitmapNow() ? liftedPieceAt(p) : -1; piece >= 0) {
                setSelection({}, {}, {piece});
                m_dragBounds = selectionBounds();
                m_drag = DragMove;
            } else if (m_tool != Cutter && !(m_tool == Select && bitmapNow()) && selectAt(p, shift)) {
                m_dragBounds = selectionBounds();
                m_drag = shift || !hasSelection() ? DragNone : DragMove;
            } else {
                m_drag = DragMarquee;
                m_dragLasso = m_lasso != bool(modifiers & Qt::AltModifier);
                m_marqueeAdds = shift;
                m_lassoPath = QPolygonF({p});
            }
        }
        if (m_drag == DragScale || m_drag == DragRotate)
            bringShapesAlong();
        m_shapesPending = m_drag == DragMove;      // a click on paint keeps the paint alone; a drag takes its lines
    }
    update();
}

void Canvas::setLeader(Canvas* leader)
{
    m_leader = leader;
    if (leader) {
        followSettings(*leader);
        connect(leader, &Canvas::toolChanged, this, [this](int tool) {
            if (m_leader)
                setTool(Tool(tool));
        });
    }
}

void Canvas::followSettings(Canvas const& leader)
{
    if (m_tabletTool < 0 && m_tool != leader.m_tool)
        setTool(leader.m_tool);
    m_swatch = leader.m_swatch;
    m_independentBitmap = leader.m_independentBitmap;
    m_bitmapColour = leader.m_bitmapColour;
    m_brushWidth = leader.m_brushWidth;
    m_brushOutline = leader.m_brushOutline;
    m_stabiliser = leader.m_stabiliser;
    m_stabiliserStrength = leader.m_stabiliserStrength;
    m_pressureFeel = leader.m_pressureFeel;
    m_tiltSensitivity = leader.m_tiltSensitivity;
    m_eraserSquare = leader.m_eraserSquare;
    m_tipShape = leader.m_tipShape;
    m_tipImage = leader.m_tipImage;
    m_dualImage = leader.m_dualImage;
    m_bitmapCanvas = leader.m_bitmapCanvas;
    m_bitmapCanvasHeight = leader.m_bitmapCanvasHeight;
    m_bitmapPpi = leader.m_bitmapPpi;
    m_bitmapCameraDensity = leader.m_bitmapCameraDensity;
    m_bitmapBasis = leader.m_bitmapBasis;
    m_autoColourArt = leader.m_autoColourArt;
    m_copyArt = leader.m_copyArt;
    m_quietFlatten = leader.m_quietFlatten;
    m_lineAutoFill = leader.m_lineAutoFill;
    m_lineOptions = leader.m_lineOptions;
    m_lineMode = leader.m_lineMode;
    m_shapeAutoFill = leader.m_shapeAutoFill;
    m_scaleThickness = leader.m_scaleThickness;
    m_pencilOpacity = leader.m_pencilOpacity;
    m_washCamera = leader.m_washCamera;
    m_washDrawing = leader.m_washDrawing;
    m_washPercent = leader.m_washPercent;
    m_washColour = leader.m_washColour;
    m_bitmapHardness = leader.m_bitmapHardness;
    m_bitmapFlow = leader.m_bitmapFlow;
    m_bitmapTip = leader.m_bitmapTip;
    m_smoothing = leader.m_smoothing;
    m_minSize = leader.m_minSize;
    m_cornerAngle = leader.m_cornerAngle;
    m_join = leader.m_join;
    m_capStart = leader.m_capStart;
    m_capEnd = leader.m_capEnd;
    m_lineTexture = leader.m_lineTexture;
    m_lineTextureAmount = leader.m_lineTextureAmount;
    m_lineTextureCrisp = leader.m_lineTextureCrisp;
    m_lineRampLow = leader.m_lineRampLow;
    m_lineRampHigh = leader.m_lineRampHigh;
    m_brushTexture = leader.m_brushTexture;
    m_brushTextureAmount = leader.m_brushTextureAmount;
    m_brushTextureCrisp = leader.m_brushTextureCrisp;
    m_brushRampLow = leader.m_brushRampLow;
    m_brushRampHigh = leader.m_brushRampHigh;
    m_autoFlatten = leader.m_autoFlatten;
    m_eraserCuts = leader.m_eraserCuts;
    m_gapSize = leader.m_gapSize;
    m_gapInPixels = leader.m_gapInPixels;
    m_paintSelectNew = leader.m_paintSelectNew;
    m_paintOverTexture = leader.m_paintOverTexture;
    m_useStoredGradient = leader.m_useStoredGradient;
    m_hasStoredGradient = leader.m_hasStoredGradient;
    m_storedGradFrom = leader.m_storedGradFrom;
    m_storedGradTo = leader.m_storedGradTo;
    m_dropperNoTransparency = leader.m_dropperNoTransparency;
    m_stickyDropper = leader.m_stickyDropper;
    m_inkShowInkable = leader.m_inkShowInkable;
    m_inkSelectNew = leader.m_inkSelectNew;
    m_inkSmart = leader.m_inkSmart;
    m_inkSelectionMode = leader.m_inkSelectionMode;
    m_inkJoinChange = leader.m_inkJoinChange;
    m_inkOrder = leader.m_inkOrder;
    m_paintAll = leader.m_paintAll;
    m_bothArts = leader.m_bothArts;
    m_lasso = leader.m_lasso;
    m_dropperAllLayers = leader.m_dropperAllLayers;
    m_drawBehind = leader.m_drawBehind;
    m_polyBehind = leader.m_polyBehind;
    m_pencilMode = leader.m_pencilMode;
    m_pushHighlight = leader.m_pushHighlight;
    m_snapping = leader.m_snapping;
    m_cutterGesture = leader.m_cutterGesture;
    m_cutterTip = leader.m_cutterTip;
    m_hideManipulator = leader.m_hideManipulator;
    m_ceControls = leader.m_ceControls;
    m_envAdvanced = leader.m_envAdvanced;
    m_eraserMinSize = leader.m_eraserMinSize;
    m_pencilMinSize = leader.m_pencilMinSize;
    for (int slot = 0; slot < 3; ++slot) {
        m_stencils[slot] = leader.m_stencils[slot];
        m_customStencils[slot] = leader.m_customStencils[slot];
    }
    m_pressureSmoothing = leader.m_pressureSmoothing;
    m_minSmoothing = leader.m_minSmoothing;
    m_pencilMinOpacity = leader.m_pencilMinOpacity;
    m_opacitySmoothing = leader.m_opacitySmoothing;
    m_singleStroke = leader.m_singleStroke;
    m_hardEdges = leader.m_hardEdges;
    m_overlayBrush = leader.m_overlayBrush;
    m_maskLayers = leader.m_maskLayers;
    m_brushShapes = leader.m_brushShapes;
    m_textFont = leader.m_textFont;
    m_textAlign = leader.m_textAlign;
    m_textSpacing = leader.m_textSpacing;
    m_textKerning = leader.m_textKerning;
    m_animate = leader.m_animate;
    m_animateRange = leader.m_animateRange;
    m_keyFrameOne = leader.m_keyFrameOne;
    m_nudgeStep = leader.m_nudgeStep;
    if (m_art != leader.m_art)
        setArt(leader.m_art);
}
