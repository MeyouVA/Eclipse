// Eclipse - the table of the kinds of effects.
#include "model/scene/EffectKinds.h"

#include <QCoreApplication>
#include <QHash>

#include <algorithm>

namespace {

using K = EffectKind;

QString shown(char const* text)
{
    return text ? QCoreApplication::translate("EffectKind", text) : QString();
}

// Type, name in files, name, label; what it does; category, menu, traits, amount (its name, how it is shown, where it starts, its most).
#define TR(text) QT_TRANSLATE_NOOP("EffectKind", text)
QVector<EffectKind> const& table()
{
    static QVector<EffectKind> const rows = {
        {Effect::Blur, "blur", TR("Blur"), nullptr,
         TR("Softens the layer"),
         TR("Filter"), "", K::Trucks | K::Softens, {nullptr, -1, 8.0, 0.0}},
        {Effect::Tint, "tint", TR("Tint"), TR("Colour Tint"),
         TR("Colours the layer towards one colour"),
         TR("Filter"), "", K::Percent, {nullptr, -1, 0.5, 0.0}},
        {Effect::Cutter, "cutter", TR("Cutter"), nullptr,
         TR("Cuts the layer by the drawing of another"),
         TR("Filter"), "", K::TakesMatte, {nullptr, -1, 8.0, 0.0}},
        {Effect::Glow, "glow", TR("Glow"), nullptr,
         TR("A soft light round the layer"),
         TR("Filter"), "", 0, {nullptr, -1, 8.0, 0.0}},
        {Effect::Shadow, "shadow", TR("Shadow"), TR("Drop Shadow"),
         TR("A shadow cast by the layer"),
         TR("Filter"), "", 0, {nullptr, -1, 6.0, 0.0}},
        {Effect::Particles, "particles", TR("Particles"), nullptr,
         TR("The layer's drawing thrown out again and again: sparks, rain, smoke"),
         TR("Particle"), "", 0, {nullptr, -1, 2.0, 0.0}},
        {Effect::Transparency, "transparency", TR("Transparency"), nullptr,
         TR("Makes the layer see-through"),
         TR("Filter"), "", K::Percent, {nullptr, -1, 0.5, 0.0}},
        {Effect::DirectionalBlur, "directionalBlur", TR("Directional Blur"), nullptr,
         TR("Smears the layer one way, as if it moved fast"),
         TR("Filter"), "", K::Trucks, {nullptr, -1, 12.0, 0.0}},
        {Effect::HueSaturation, "hueSaturation", TR("Hue-Saturation"), nullptr,
         TR("Turns the colours round the wheel, richer or greyer, lighter or darker"),
         TR("Filter"), "", K::Percent, {nullptr, -1, 1.0, 0.0}},
        {Effect::BrightnessContrast, "brightnessContrast", TR("Brightness-Contrast"), nullptr,
         TR("Makes the layer brighter or darker, with more or less contrast"),
         TR("Filter"), "", K::Percent, {nullptr, -1, 1.0, 0.0}},
        {Effect::Grain, "grain", TR("Grain"), nullptr,
         TR("A film grain over the layer, new each frame"),
         TR("Filter"), "", K::Percent, {nullptr, -1, 0.3, 0.0}},
        {Effect::RadialBlur, "radialBlur", TR("Radial Blur"), nullptr,
         TR("Smears the layer along the lines from its middle, as if it rushed at the camera"),
         TR("Filter"), "", K::Trucks | K::Percent, {nullptr, -1, 0.15, 0.0}},
        {Effect::ColourScale, "colourScale", TR("Colour-Scale"), nullptr,
         TR("Multiplies the layer's red, green and blue by a colour"),
         TR("Filter"), "", K::Percent, {nullptr, -1, 1.0, 0.0}},
        {Effect::Negate, "negate", TR("Negate"), nullptr,
         TR("Turns the layer's colours to their opposites, as a film negative"),
         TR("Filter"), "", K::Percent, {nullptr, -1, 1.0, 0.0}},
        {Effect::Median, "median", TR("Median"), nullptr,
         TR("Takes out specks and grain while keeping the edges sharp"),
         TR("Filter"), "", 0, {nullptr, -1, 2.0, 0.0}},
        {Effect::Ripple, "ripple", TR("Ripple"), nullptr,
         TR("Rocks the layer with moving waves, as if seen through water or heat"),
         TR("Filter"), "", 0, {nullptr, -1, 8.0, 0.0}},
        {Effect::Tone, "tone", TR("Tone"), nullptr,
         TR("Darkens the layer in a colour where the drawing of a matte layer lies over it, as a cartoon tone"),
         TR("Filter"), "", K::TakesMatte, {nullptr, -1, 2.0, 0.0}},
        {Effect::Highlight, "highlight", TR("Highlight"), nullptr,
         TR("Lightens the layer in a colour where the drawing of a matte layer lies over it"),
         TR("Filter"), "", K::TakesMatte, {nullptr, -1, 2.0, 0.0}},
        {Effect::Bloom, "bloom", TR("Bloom"), nullptr,
         TR("The bright parts of the layer glow out over it"),
         TR("Filter"), "", 0, {nullptr, -1, 12.0, 0.0}},
        {Effect::Pixelate, "pixelate", TR("Pixelate"), nullptr,
         TR("Turns the layer into blocks of colour"),
         TR("Filter"), "", 0, {nullptr, -1, 10.0, 0.0}},
        {Effect::Turbulence, "turbulence", TR("Turbulence"), nullptr,
         TR("Pushes the layer about with a moving noise, as heat haze or smoke"),
         TR("Filter"), "", 0, {nullptr, -1, 6.0, 0.0}},
        {Effect::MatteGenerator, "matteGenerator", TR("Matte Generator"), nullptr,
         TR("Makes the layer a soft matte round its drawing, for a cutter or a tone to take"),
         TR("Filter"), "", 0, {nullptr, -1, 30.0, 0.0}},
        {Effect::BlackWhite, "blackWhite", TR("Black & White"), nullptr,
         TR("Turns the layer's colours grey, as light as they were"),
         TR("Filter"), "", K::Percent, {nullptr, -1, 1.0, 0.0}},
        {Effect::MatteResize, "matteResize", TR("Matte Resize"), nullptr,
         TR("Grows or shrinks what is painted on the layer, all round"),
         TR("Filter"), "", 0, {nullptr, -1, 4.0, 0.0}},
        {Effect::MatteBlur, "matteBlur", TR("Matte Blur"), nullptr,
         TR("Blurs the layer only where the drawing of a matte layer lies over it"),
         TR("Filter"), "", K::TakesMatte | K::Trucks, {nullptr, -1, 8.0, 0.0}},
        {Effect::Gradient, "gradient", TR("Gradient"), nullptr,
         TR("Colours the layer from one colour to another, across it or from its middle out"),
         TR("Filter"), "", K::Percent, {nullptr, -1, 1.0, 0.0}},
        {Effect::ChannelSelector, "channelSelector", TR("Channel Selector"), nullptr,
         TR("One of the layer's channels (red, green, blue or opacity) as grey"),
         TR("Filter"), "", 0, {nullptr, -1, 8.0, 0.0}},
        {Effect::Crop, "crop", TR("Crop"), nullptr,
         TR("Keeps only what lies inside a rectangle"),
         TR("Filter"), "", 0, {nullptr, -1, 8.0, 0.0}},
        {Effect::RemoveTransparency, "removeTransparency", TR("Remove Transparency"), nullptr,
         TR("Makes what is mostly opaque wholly so, and takes the rest away"),
         TR("Filter"), "", 0, {nullptr, -1, 0.5, 0.0}},
        {Effect::MatteComposite, "matteComposite", TR("Matte Composite"), nullptr,
         TR("Turns the layer into a white matte of itself"),
         TR("Filter"), "", 0, {nullptr, -1, 8.0, 0.0}},
        {Effect::VariableBlur, "variableBlur", TR("Variable Blur"), nullptr,
         TR("Blurs the layer as much as the drawing of a matte layer is light"),
         TR("Filter"), "", K::TakesMatte, {nullptr, -1, 12.0, 0.0}},
        {Effect::MotionBlur, "motionBlur", TR("Motion Blur"), nullptr,
         TR("A fading trail of the layer as it was on the frames before"),
         TR("Filter"), "", 0, {nullptr, -1, 4.0, 0.0}},
        {Effect::ColourCurves, "colourCurves", TR("Colour Curves"), nullptr,
         TR("Each colour level changed along a curve: for all three colours, or red, green and blue alone"),
         TR("Filter"), "", 0, {nullptr, -1, 1.0, 0.0}},
        {Effect::Focus, "focus", TR("Focus"), nullptr,
         TR("Depth of field: the layer blurred the further it stands from the depth in focus"),
         TR("Filter"), "", 0, {nullptr, -1, 4.0, 0.0}},
        {Effect::ApplyPeg, "applyPeg", TR("Apply Peg Transformation"), nullptr,
         TR("The picture moved as another layer (a peg) moves"),
         TR("Move"), "", 0, {nullptr, -1, 1.0, 0.0}},
        {Effect::ApplyCamera, "applyCamera", TR("Apply Camera"), nullptr,
         TR("What comes in, seen through a second camera (or moving with it); in a graph, each layer in its own depth"),
         TR("Move"), "", 0, {nullptr, -1, 1.0, 0.0}},
        {Effect::ScaleOutput, "scaleOutput", TR("Scale Output"), nullptr,
         TR("The picture made at a fraction of the resolution"),
         TR("Output"), "", 0, {nullptr, -1, 0.5, 0.0}},
        {Effect::Script, "script", TR("Script"), nullptr,
         TR("A JavaScript run on the picture each frame"),
         TR("Filter"), "", 0, {nullptr, -1, 1.0, 0.0}},
        {Effect::External, "external", TR("External"), nullptr,
         TR("A program run on the picture each frame (it reads {in} and writes {out})"),
         TR("Filter"), "", 0, {nullptr, -1, 1.0, 0.0}},
        {Effect::Blending, "blending", TR("Blending"), nullptr,
         TR("Lays the picture over the one at its second input as a blend mode says (in a graph wired by hand)"),
         TR("Combine"), nullptr, K::TakesMatte, {nullptr, -1, 8.0, 0.0}},
        {Effect::GenericComposite, "genericComposite", TR("Generic Composite"), nullptr,
         TR("Puts the picture onto the one at its second input by a colour and an alpha operation (in a graph wired by hand)"),
         TR("Combine"), nullptr, K::GraphOnly | K::SecondInput, {nullptr, -1, 1.0, 0.0}},
        {Effect::ImageSwitch, "imageSwitch", TR("Image Switch"), nullptr,
         TR("Passes on one of its inputs, chosen by a port index that can be animated (in a graph wired by hand)"),
         TR("Combine"), nullptr, K::GraphOnly, {nullptr, -1, 0.0, 0.0}},
        {Effect::LayerSelector, "layerSelector", TR("Layer Selector"), nullptr,
         TR("Only some art layers of the layer that comes in: Line Art, Colour Art, Underlay, Overlay (in a graph wired by hand)"),
         TR("Filter"), nullptr, K::GraphOnly, {nullptr, -1, 1.0, 0.0}},
        {Effect::ChromaKey, "chromaKey", TR("Chroma Keying"), nullptr,
         TR("Takes away a backing colour, as a green screen, and its spill from what stays"),
         TR("Filter"), "", 0, {nullptr, -1, 0.3, 0.0}},
        {Effect::DifferenceKeyer, "differenceKeyer", TR("RGB Difference Keyer"), nullptr,
         TR("Takes away what matches a clean picture of the background at its second input (in a graph wired by hand)"),
         TR("Filter"), nullptr, K::GraphOnly | K::SecondInput, {nullptr, -1, 0.1, 0.0}},
        {Effect::LuminanceThreshold, "luminanceThreshold", TR("Luminance Threshold"), nullptr,
         TR("Keeps what is lighter than a threshold (or, inverted, darker) as a matte"),
         TR("Filter"), "", 0, {nullptr, -1, 0.5, 0.0}},
        {Effect::Visibility, "visibility", TR("Visibility"), nullptr,
         TR("Shows what comes in only in the Camera view, or only when rendered (in a graph wired by hand)"),
         TR("Misc"), nullptr, K::GraphOnly, {nullptr, -1, 1.0, 0.0}},
        {Effect::FieldChart, "fieldChart", TR("Field Chart"), nullptr,
         TR("A 12-field chart of the camera frame over the layer"),
         TR("Generator"), "", 0, {nullptr, -1, 1.0, 0.0}},
        {Effect::GaussianBlur, "gaussianBlur", TR("Blur-Gaussian"), nullptr,
         TR("A smooth blur, more across or more up and down as you choose"),
         TR("Blur"), TR("More Blurs"), K::Softens, {QT_TRANSLATE_NOOP("Effect", "Blurriness"), 2, 6.0, 500.0}},
        {Effect::BoxBlur, "boxBlur", TR("Blur-Box"), nullptr,
         TR("A fast blur in passes, across and up and down"),
         TR("Blur"), TR("More Blurs"), K::Softens, {QT_TRANSLATE_NOOP("Effect", "Radius"), 2, 6.0, 500.0}},
        {Effect::ZoomBlur, "zoomBlur", TR("Blur-Radial-Zoom"), nullptr,
         TR("A blur towards a centre (zoom), round it (radial) or both (spiral)"),
         TR("Blur"), TR("More Blurs"), K::Softens, {QT_TRANSLATE_NOOP("Effect", "Blur"), 1, 0.2, 1.0}},
        {Effect::BokehBlur, "bokehBlur", TR("Bokeh Blur"), nullptr,
         TR("Blurs through the shape of a lens, the bright spots spreading most"),
         TR("Blur"), TR("More Blurs"), K::Softens, {QT_TRANSLATE_NOOP("Effect", "Radius"), 2, 8.0, 300.0}},
        {Effect::AntiFlicker, "antiFlicker", TR("Anti-Flicker"), nullptr,
         TR("A slight blur up and down, against flickering lines on television"),
         TR("Blur"), TR("More Blurs"), 0, {QT_TRANSLATE_NOOP("Effect", "Strength"), 2, 1.0, 50.0}},
        {Effect::UnsharpMask, "unsharpMask", TR("Unsharp Mask"), nullptr,
         TR("Sharpens the picture: its difference from a blur added back"),
         TR("Blur"), TR("More Blurs"), 0, {QT_TRANSLATE_NOOP("Effect", "Radius"), 2, 3.0, 200.0}},
        {Effect::ColourFade, "colourFade", TR("Colour-Fade"), nullptr,
         TR("Fades the colours towards one colour, in RGB, HSV or HSL"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {QT_TRANSLATE_NOOP("Effect", "Fade"), 1, 0.5, 1.0}},
        {Effect::ColourOverride, "colourOverride", TR("Colour-Override"), nullptr,
         TR("The layer that comes in drawn in other colours, colour by colour of the palette (in a graph wired by hand)"),
         TR("Colour-Correct"), nullptr, K::GraphOnly, {nullptr, 0, 1.0, 1.0}},
        {Effect::ChannelSwap, "channelSwap", TR("Channel-Swap"), nullptr,
         TR("Each channel taken from another (red from blue, and so on)"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {QT_TRANSLATE_NOOP("Effect", "Amount"), 1, 1.0, 1.0}},
        {Effect::ColourLevels, "colourLevels", TR("Colour Levels"), nullptr,
         TR("Input and output black and white, and gamma, for all colours or one channel"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {QT_TRANSLATE_NOOP("Effect", "Amount"), 1, 1.0, 1.0}},
        {Effect::ColourScreen, "colourScreen", TR("Colour-Screen"), nullptr,
         TR("Keeps only what lies within ranges of red, green and blue"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {QT_TRANSLATE_NOOP("Effect", "Amount"), 1, 1.0, 1.0}},
        {Effect::Contrast, "contrast", TR("Contrast"), nullptr,
         TR("Pushes the darks and the lights away from a mid point"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {QT_TRANSLATE_NOOP("Effect", "Amount"), 1, 1.0, 1.0}},
        {Effect::Gamma, "gamma", TR("Gamma"), nullptr,
         TR("Gamma correction, for the whole picture or each channel"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {QT_TRANSLATE_NOOP("Effect", "Amount"), 1, 1.0, 1.0}},
        {Effect::ColourBanding, "colourBanding", TR("Colour Banding"), nullptr,
         TR("Turns the picture into bands of up to four colours by how light it is"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {QT_TRANSLATE_NOOP("Effect", "Amount"), 1, 1.0, 1.0}},
        {Effect::Dither, "dither", TR("Dither"), nullptr,
         TR("A fine noise that hides the steps between colours"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {QT_TRANSLATE_NOOP("Effect", "Magnitude"), 3, 1.0, 16.0}},
        {Effect::IncreaseOpacity, "increaseOpacity", TR("Increase Opacity"), nullptr,
         TR("Makes the picture more opaque by a factor"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {QT_TRANSLATE_NOOP("Effect", "Factor"), 3, 2.0, 100.0}},
        {Effect::ColourSpace, "colourSpace", TR("Colour Space"), nullptr,
         TR("Converts the picture from one colour space to another (Scene Settings: Colour)"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {nullptr, 0, 1.0, 1.0}},
        {Effect::LookUpTable, "lookUpTable", TR("Look-Up Table"), nullptr,
         TR("Changes the colours through a LUT file: .cube, .3dl, .spi1d, .spi3d, .csp, .clf, .cdl and more"),
         TR("Colour-Correct"), TR("More Colour Corrections"), 0, {QT_TRANSLATE_NOOP("Effect", "Mix"), 1, 1.0, 1.0}},
        {Effect::Shine, "shine", TR("Shine"), nullptr,
         TR("Rays of light coming from the bright parts, away from a light"),
         TR("Light"), TR("Light"), 0, {QT_TRANSLATE_NOOP("Effect", "Ray Length"), 2, 60.0, 2000.0}},
        {Effect::LensFlare, "lensFlare", TR("Lens Flare"), nullptr,
         TR("The rings and glow of a light shining into the lens"),
         TR("Light"), TR("Light"), 0, {QT_TRANSLATE_NOOP("Effect", "Intensity"), 3, 1.0, 4.0}},
        {Effect::BurnIn, "burnIn", TR("Burn-In"), nullptr,
         TR("Text over the frame: its number, the scene's name, the time code"),
         TR("Generator"), TR("Generate"), 0, {QT_TRANSLATE_NOOP("Effect", "Text Size"), 2, 24.0, 500.0}},
        {Effect::TurbulentNoise, "turbulentNoise", TR("Turbulent Noise"), nullptr,
         TR("A cloud of noise that can change from frame to frame"),
         TR("Generator"), TR("Generate"), 0, {QT_TRANSLATE_NOOP("Effect", "Opacity"), 1, 1.0, 1.0}},
        {Effect::Grid, "grid", TR("Grid"), nullptr,
         TR("A grid of cells over the camera frame, numbered along the edges"),
         TR("Generator"), TR("Generate"), 0, {QT_TRANSLATE_NOOP("Effect", "Line Width"), 3, 1.0, 20.0}},
        {Effect::Refract, "refract", TR("Refract"), nullptr,
         TR("Bends the picture through the bumps of the picture at its second input, as through glass or heat (in a graph wired by hand)"),
         TR("Deformation"), nullptr, K::GraphOnly | K::SecondInput, {QT_TRANSLATE_NOOP("Effect", "Magnitude"), 2, 10.0, 500.0}},
        {Effect::Shake, "shake", TR("Shake"), nullptr,
         TR("Moves and turns the picture about at random, smoothly"),
         TR("Move"), TR("Move"), 0, {QT_TRANSLATE_NOOP("Effect", "Amount"), 1, 1.0, 1.0}},
        {Effect::Quake, "quake", TR("Quake"), nullptr,
         TR("Jolts the picture about at random, each jolt held for some frames"),
         TR("Move"), TR("Move"), 0, {QT_TRANSLATE_NOOP("Effect", "Amount"), 1, 1.0, 1.0}},
        {Effect::HoldTiming, "holdTiming", TR("Hold Timing"), nullptr,
         TR("Holds the pictures and moves of what comes in for so many frames (on twos, threes ...)"),
         TR("Timing"), TR("Timing"), K::Timing, {nullptr, 0, 1.0, 1.0}},
        {Effect::HoldTransformationTiming, "holdTransformationTiming", TR("Hold Transformation Timing"), nullptr,
         TR("Holds only the moves of what comes in for so many frames; the drawings change as they do"),
         TR("Timing"), TR("Timing"), K::Timing, {nullptr, 0, 1.0, 1.0}},
        {Effect::Retime, "retime", TR("Retime"), nullptr,
         TR("Shows what comes in as at another frame: so many frames on, or the frame a target says"),
         TR("Timing"), TR("Timing"), K::Timing, {QT_TRANSLATE_NOOP("Effect", "Target Frame"), 0, 1.0, 100000.0}},
        {Effect::RetimeTransformation, "retimeTransformation", TR("Retime Transformation"), nullptr,
         TR("Moves what comes in as at another frame, its drawings as they are"),
         TR("Timing"), TR("Timing"), K::Timing, {QT_TRANSLATE_NOOP("Effect", "Target Frame"), 0, 1.0, 100000.0}},
        {Effect::Loop, "loop", TR("Loop"), nullptr,
         TR("Loops the pictures and moves of what comes in: frames Loop Start to Loop End over and over"),
         TR("Timing"), TR("Timing"), K::Timing, {nullptr, 0, 1.0, 1.0}},
        {Effect::LoopTransformation, "loopTransformation", TR("Loop Transformation"), nullptr,
         TR("Loops only the moves of what comes in, to make cycles; the drawings change as they do"),
         TR("Timing"), TR("Timing"), K::Timing, {nullptr, 0, 1.0, 1.0}},
        {Effect::NormalMap, "normalMap", TR("Normal Map"), nullptr,
         TR("Computes the normal of all vector drawings above, as colours"),
         TR("Light"), TR("Light"), 0, {QT_TRANSLATE_NOOP("Effect", "Bevel"), 2, 8.0, 500.0}},
        {Effect::LightShader, "lightShader", TR("Light Shader"), nullptr,
         TR("This creates illumination from light source over the shape of what is drawn"),
         TR("Light"), TR("Light"), 0, {QT_TRANSLATE_NOOP("Effect", "Bevel"), 2, 8.0, 500.0}},
        {Effect::ShapeCurve, "shapeCurve", TR("Shape-Curve"), nullptr,
         TR("Draws a curve from one position to another, led by two handles, in a colour and width of its own"),
         TR("Generator"), TR("Generate"), 0, {QT_TRANSLATE_NOOP("Effect", "Line Width"), 2, 6.0, 500.0}},
        {Effect::AnimatePencilTexture, "animatePencilTexture", TR("Animate Pencil Texture"), nullptr,
         TR("The grain of the pencil lines of the layer that comes in moved along them each frame (in a graph wired by hand)"),
         TR("Filter"), nullptr, K::GraphOnly, {nullptr, 0, 1.0, 1.0}},
        {Effect::Glue, "glue", TR("Glue"), nullptr,
         TR("Joins the picture to the one at its second input"),
         nullptr, nullptr, K::TakesMatte, {nullptr, -1, 10.0, 0.0}},
    };
    return rows;
}
#undef TR

}

EffectKind const& EffectKind::of(Effect::Type type)
{
    static QVector<int> const places = [] {
        QVector<int> at(Effect::TypeCount, 0);
        for (int i = 0; i < table().size(); ++i)
            at[table()[i].type] = i;
        return at;
    }();
    return table()[places[std::clamp(int(type), 0, int(Effect::TypeCount) - 1)]];
}

QVector<EffectKind> const& EffectKind::all()
{
    return table();
}

int EffectKind::typeOf(QString const& file)
{
    static QHash<QString, int> const types = [] {
        QHash<QString, int> by;
        for (EffectKind const& k : table())
            by.insert(QString::fromLatin1(k.file), k.type);
        return by;
    }();
    return types.value(file, -1);
}

QString EffectKind::shownName() const { return shown(name); }
QString EffectKind::shownLabel() const { return shown(label ? label : name); }
QString EffectKind::shownAbout() const { return shown(about); }
QString EffectKind::shownCategory() const { return shown(category); }
QString EffectKind::shownMenu() const { return menu && *menu ? shown(menu) : QString(); }

bool Effect::trucks(Type type) { return EffectKind::of(type).is(EffectKind::Trucks); }
bool Effect::graphOnly(Type type) { return EffectKind::of(type).is(EffectKind::GraphOnly); }
Effect::Amount Effect::amountOf(Type type) { return EffectKind::of(type).amount; }
