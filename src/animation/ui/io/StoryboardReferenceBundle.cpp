// Eclipse - a closed Storyboard picture range read as data, never as a project to open.
#include "animation/ui/io/StoryboardReferenceBundle.h"

#include <QCoreApplication>

#ifdef Q_OS_WIN
#include "animation/ui/io/PlainPcmWave.h"
#include "model/scene/Scene.h"
#include "model/scene/SceneProject.h"
#include "platform/LocalFolderStagingWindows.h"

#include <QBuffer>
#include <QColorSpace>
#include <QCryptographicHash>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

#include <array>
#include <cmath>
#endif

namespace storyboard_reference {
namespace {
QString tr(char const* message) { return QCoreApplication::translate("StoryboardReferenceBundle", message); }

#ifdef Q_OS_WIN
namespace Local = local_files_windows;
constexpr auto manifestName = "picture-range.json";
constexpr auto waveName = "soundtrack.wav";
constexpr auto relativeWave = "audio/soundtrack.wav";
constexpr int maxFrames = 120;
constexpr int maxSide = 4096;
constexpr qint64 maxFramePixels = 4 * 1024 * 1024;
constexpr qint64 maxPixels = 32 * 1024 * 1024;
constexpr quint64 maxManifest = 32 * 1024;
constexpr quint64 maxOnePng = 20 * 1024 * 1024;
constexpr quint64 maxPngBytes = 64 * 1024 * 1024;
constexpr quint64 maxPcm = 32 * 1024 * 1024;
constexpr qint64 maxLabel = qint64(std::numeric_limits<int>::max()) + 100000000;
constexpr QByteArrayView pngMagic("\x89PNG\r\n\x1a\n", 8);

struct Index {
    Contents contents;
    QStringList pictures; // All names are regenerated from the verified numbers, not resolved from JSON.
};

bool fields(QJsonObject const& o, std::initializer_list<char const*> set)
{
    return o.size() == qsizetype(set.size())
        && std::all_of(set.begin(), set.end(), [&](char const* key) { return o.contains(QLatin1String(key)); });
}

qint64 integer(QJsonObject const& o, char const* key, qint64 low, qint64 high)
{
    auto const v = o[QLatin1String(key)];
    qint64 const n = v.toInteger(-1);
    return v.isDouble() && n >= low && n <= high && v.toDouble() == double(n) ? n : -1;
}

std::optional<Index> parse(QByteArray const& bytes, QString& issue)
{
    auto const bad = [&](char const* reason) -> std::optional<Index> {
        issue = tr(reason);
        return std::nullopt;
    };
    auto const doc = QJsonDocument::fromJson(bytes);
    // The exporter produces a compact canonical index. Besides excluding other encodings, requiring
    // those bytes rules out duplicate members (QJson would otherwise retain only one).
    if (!doc.isObject() || doc.toJson(QJsonDocument::Compact) != bytes)
        return bad("This is not the original compact picture range index. Export the range again.");
    auto o = doc.object();
    auto const version = integer(o, "version", 1, 2);
    auto const sound = o.take(QLatin1String("soundtrack"));
    if (!fields(o, {"firstFrame", "format", "fps", "frameCount", "frames", "height", "lastFrame", "transparent", "version", "width"})
        || o["format"].toString() != u"Eclipse Storyboard Picture Range" || o["transparent"] != QJsonValue(true)
        || version < 0 || (version == 1 && !sound.isUndefined()) || (version == 2 && !sound.isObject()))
        return bad("Choose an Eclipse Storyboard Picture Range index, version 1 or 2.");

    Index found;
    auto& contents = found.contents;
    qint64 const count = integer(o, "frameCount", 1, maxFrames);
    auto const width = integer(o, "width", 1, maxSide), height = integer(o, "height", 1, maxSide);
    auto const head = integer(o, "firstFrame", 1, maxLabel), last = integer(o, "lastFrame", 1, maxLabel);
    auto const shape = o["frames"].toArray();
    contents.fps = o["fps"].toDouble(0.0);
    if (count < 0 || width < 0 || height < 0 || !std::isfinite(contents.fps) || contents.fps < 1.0 || contents.fps > 240.0
        || head < 0 || last != head + count - 1 || shape.size() != count)
        return bad("The picture range has unsupported dimensions, frame numbers, frame count, or rate.");
    if (width * height > maxFramePixels || width * height * count > maxPixels)
        return bad("Choose a shorter or smaller picture range: at most 4,194,304 pixels per picture and 33,554,432 pixels across this scene.");
    contents.size = QSize(int(width), int(height));
    int digits = 0;
    for (qsizetype i = 0; i < shape.size(); ++i) {
        auto const item = shape.at(i).toObject();
        qint64 const label = head + i;
        auto const name = item["file"].toString();
        constexpr qsizetype nameLength = QStringView(u"frame_.png").size();
        if (!digits)
            digits = int(name.size() - nameLength);
        if (digits < 6 || digits > 10 || name.size() != nameLength + digits)
            return bad("A listed picture does not have an exported numbered filename.");
        auto const exact = QStringLiteral("frame_%1.png").arg(label, digits, 10, QLatin1Char('0'));
        int const scene = int(integer(item, "scene", 1, std::numeric_limits<int>::max()));
        int const panel = int(integer(item, "panel", 1, std::numeric_limits<int>::max()));
        int const panelFrame = int(integer(item, "panelFrame", 1, std::numeric_limits<int>::max()));
        bool const dissolve = item["dissolve"].toBool();
        if (!fields(item, {"dissolve", "file", "frame", "panel", "panelFrame", "scene"}) || !item["dissolve"].isBool()
            || exact != name || integer(item, "frame", 1, maxLabel) != label
            || scene < 1 || panel < 1 || panelFrame < 1 || (dissolve && (!i || scene < 2 || panel != 1)))
            return bad("A listed picture does not match its exact frame, filename, or panel position.");
        if (i) {
            auto const& before = contents.frames.last();
            bool const same = scene == before.scene && panel == before.panel;
            bool const nextPanel = scene == before.scene && panel == qint64(before.panel) + 1;
            bool const nextScene = scene == qint64(before.scene) + 1 && panel == 1;
            if (same ? panelFrame != qint64(before.panelFrame) + 1 || (dissolve && !before.dissolve)
                     : (!nextPanel && !nextScene) || panelFrame != 1)
                return bad("A listed picture does not continue the exported scene and panel order.");
        }
        contents.frames.append({label, scene, panel, panelFrame, dissolve});
        found.pictures.append(exact);
    }
    if (version == 2) {
        auto const a = sound.toObject();
        if (!fields(a, {"bitsPerSample", "channels", "copiedSampleFrames", "file", "leadSilenceSampleFrames",
                        "sampleFrames", "sampleRate", "sampleZeroFrame", "state", "tailSilenceSampleFrames"})
            || a["file"].toString() != QLatin1String(waveName) || integer(a, "sampleZeroFrame", 1, maxLabel) != head
            || integer(a, "bitsPerSample", 16, 16) != 16)
            return bad("The soundtrack index does not align its supported WAV to the first picture.");
        Audio audio;
        audio.rate = int(integer(a, "sampleRate", 8000, 192000));
        audio.channels = int(integer(a, "channels", 1, 2));
        audio.samples = integer(a, "sampleFrames", 1, qint64(maxPcm) / 2);
        audio.lead = integer(a, "leadSilenceSampleFrames", 0, audio.samples);
        audio.tail = integer(a, "tailSilenceSampleFrames", 0, audio.samples);
        auto const copied = integer(a, "copiedSampleFrames", 0, audio.samples);
        if (audio.rate < 0 || audio.channels < 0 || audio.samples < 0 || audio.lead < 0 || audio.tail < 0 || copied < 0
            || audio.samples * audio.channels * 2 > qint64(maxPcm) || audio.lead + copied + audio.tail != audio.samples)
            return bad("The soundtrack sample count, silence, or PCM size is invalid. Up to 32 MiB of PCM is supported.");
        // Storyboard rounds the two original boundaries independently. A rebased range can legitimately differ
        // by a sample from rounding the duration alone. Keep the emitted length, not a recomputed trim.
        qint64 const animationCapacity = qint64(std::ceil(double(count) / contents.fps * audio.rate));
        if (audio.samples > animationCapacity || audio.samples + 1 < animationCapacity)
            return bad("The soundtrack length does not fit the exact Animation frame span.");
        auto const state = a["state"].toString();
        if (state == u"source" && copied > 0)
            audio.state = Audio::State::Source;
        else if (copied == 0 && audio.lead == 0 && audio.tail == audio.samples) {
            if (state == u"muted")
                audio.state = Audio::State::Muted;
            else if (state == u"outside-clip")
                audio.state = Audio::State::OutsideClip;
            else if (state == u"after-source")
                audio.state = Audio::State::AfterSource;
            else
                return bad("The soundtrack silence does not match its listed state.");
        } else {
            return bad("The soundtrack silence does not match its listed state.");
        }
        contents.audio = audio;
    }
    return found;
}

bool checkedWave(QByteArrayView bytes, Audio const& expected)
{
    qsizetype const stride = 2 * expected.channels;
    if (bytes.size() != 44 + expected.samples * stride)
        return false;
    auto const info = plain_pcm_wave::header(bytes.first(44), quint64(bytes.size()));
    if (!info || info->rate != expected.rate || info->channels != expected.channels || info->sampleFrames != expected.samples)
        return false;
    auto zero = [](QByteArrayView data) { return std::all_of(data.begin(), data.end(), [](char v) { return v == 0; }); };
    return zero(bytes.sliced(44, expected.lead * stride)) && zero(bytes.last(expected.tail * stride));
}

struct Chunk {
    QByteArrayView kind;
    QByteArrayView data;
    QByteArrayView raw;
};

std::optional<Chunk> chunkAt(QByteArrayView file, qsizetype at)
{
    if (at < 0 || at > file.size() - 12)
        return std::nullopt;
    qsizetype const size = qFromBigEndian<quint32>(file.data() + at);
    if (size > file.size() - at - 12)
        return std::nullopt;
    return Chunk{file.sliced(at + 4, 4), file.sliced(at + 8, size), file.sliced(at, size + 12)};
}

quint32 crc32(QByteArrayView bytes)
{
    static constexpr auto table = [] {
        std::array<quint32, 256> values{};
        for (quint32 i = 0; i < values.size(); ++i) {
            quint32 n = i;
            for (int b = 0; b < 8; ++b)
                n = (n >> 1) ^ ((n & 1u) ? 0xedb88320u : 0u);
            values[i] = n;
        }
        return values;
    }();
    quint32 n = 0xffffffffu;
    for (unsigned char b : bytes)
        n = table[(n ^ b) & 255u] ^ (n >> 8);
    return n ^ 0xffffffffu;
}

// Match the bundled PNG writer's own sRGB descriptor byte for byte. Do not give incoming ICC,
// text, animation, EXIF or other ancillary data to a codec. The decoder below sees only pixels.
std::pair<QByteArray, QByteArray> standardProfile()
{
    QImage pixel(1, 1, QImage::Format_ARGB32_Premultiplied);
    pixel.fill(Qt::transparent);
    pixel.setColorSpace(QColorSpace::SRgb);
    QByteArray bytes;
    QBuffer output(&bytes);
    if (!output.open(QIODevice::WriteOnly) || !QImageWriter(&output, QByteArrayLiteral("png")).write(pixel))
        return {};
    for (qsizetype at = pngMagic.size(); auto const chunk = chunkAt(bytes, at); at += chunk->raw.size())
        if (chunk->kind == "iCCP" || chunk->kind == "sRGB")
            return {chunk->kind.toByteArray(), chunk->data.toByteArray()};
    return {};
}

QImage checkedPicture(QByteArrayView bytes, QSize size)
{
    if (bytes.size() < 8 || bytes.first(8) != pngMagic)
        return {};
    static auto const profile = standardProfile();
    if (profile.first.isEmpty())
        return {};
    QByteArray pixels(pngMagic.data(), pngMagic.size());
    pixels.reserve(bytes.size());
    int idats = 0;
    bool okColour = false, physical = false, complete = false;
    qsizetype pos = pngMagic.size();
    while (auto const chunk = chunkAt(bytes, pos)) {
        auto const& [kind, data, raw] = *chunk;
        if (crc32(raw.sliced(4, raw.size() - 8)) != qFromBigEndian<quint32>(raw.last(4).data()))
            return {};
        if (pos == pngMagic.size()) {
            if (kind != "IHDR" || data.size() != 13 || qFromBigEndian<quint32>(data.data()) != quint32(size.width())
                || qFromBigEndian<quint32>(data.data() + 4) != quint32(size.height())
                || data.sliced(8) != QByteArrayView("\x08\x06\0\0\0", 5))
                return {};
            pixels.append(raw.data(), raw.size());
        } else if (kind == "IDAT" && okColour && !data.isEmpty() && ++idats <= 4096) {
            pixels.append(raw.data(), raw.size());
        } else if (kind == "IEND" && idats && data.isEmpty() && pos + raw.size() == bytes.size()) {
            pixels.append(raw.data(), raw.size());
            complete = true;
            break;
        } else if (!idats && !okColour && kind == profile.first && data == profile.second) {
            okColour = true;
        } else if (!idats && !physical && kind == "pHYs" && data.size() == 9 && (data[8] == 0 || data[8] == 1)) {
            physical = true;
        } else {
            return {};
        }
        pos += raw.size();
    }
    if (!complete)
        return {};
    QBuffer input(&pixels);
    if (!input.open(QIODevice::ReadOnly))
        return {};
    QImageReader reader(&input, QByteArrayLiteral("png"));
    reader.setAutoDetectImageFormat(false);
    reader.setAutoTransform(false);
    auto picture = reader.read();
    if (picture.size() != size || picture.depth() != 32 || !picture.hasAlphaChannel())
        return {};
    picture.setColorSpace(QColorSpace::SRgb);
    return picture;
}

enum class SoundFiles { Include, Ignore };

struct ClosedInputs {
    struct File {
        QString name;
        Local::Stamp stamp;
        QByteArray digest;
    };
    Local::Path root;
    Local::Identity sourceId;
    std::vector<File> inputs;

    struct Opened {
        Local::Directory directory;
        std::vector<Local::Handle> pins;
        Index index;
    };

    static bool defaultStream(Local::Handle const& file)
    {
        // A default data stream only. Use a fixed buffer and refuse if Windows cannot completely
        // describe the file in it. No named stream is opened.
        alignas(FILE_STREAM_INFO) std::byte storage[256]{};
        if (!GetFileInformationByHandleEx(file.ptr, FileStreamInfo, storage, sizeof storage))
            return false;
        auto const& stream = *reinterpret_cast<FILE_STREAM_INFO const*>(storage);
        constexpr wchar_t name[] = L"::$DATA";
        return !stream.NextEntryOffset && stream.StreamNameLength == sizeof(name) - sizeof(wchar_t)
            && std::memcmp(stream.StreamName, name, stream.StreamNameLength) == 0;
    }

    bool pin(Local::Directory const& dir, QString const& name, quint64 sizeLimit, std::vector<Local::Handle>& pins)
    {
        auto held = Local::openAt(dir.leaf(), name, false, FILE_READ_DATA);
        auto const stamp = Local::inspect(held, false);
        if (!stamp || stamp->id.volume != sourceId.volume || !stamp->size || stamp->size > sizeLimit || !defaultStream(held))
            return false;
        inputs.push_back({name, *stamp, {}});
        pins.push_back(std::move(held));
        return true;
    }

    QByteArray read(Local::Handle const& held, size_t i) const
    {
        auto const& stamp = inputs[i].stamp;
        auto data = Local::read(held, stamp.size, true);
        return quint64(data.size()) == stamp.size && Local::inspect(held, false) == stamp ? data : QByteArray();
    }

    static QByteArray fingerprint(QByteArray const& bytes)
    {
        return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    }

    QByteArray reviewed(Local::Handle const& held, size_t i) const
    {
        auto data = read(held, i);
        return !data.isEmpty() && fingerprint(data) == inputs[i].digest ? data : QByteArray();
    }

    std::optional<Opened> open(QString const& path, SoundFiles sound, QString& issue)
    {
        auto const fail = [&](char const* message) -> std::optional<Opened> {
            issue = tr(message);
            return std::nullopt;
        };
        auto selected = Local::absolute(path);
        if (!selected || selected->parts.size() < 2 || selected->parts.takeLast() != QLatin1String(manifestName))
            return fail("Choose the picture-range.json file from an ordinary local Storyboard picture range folder.");
        root = *selected;
        auto dir = Local::directory(root);
        if (!dir)
            return fail("The picture range must be in a local Windows NTFS folder without links or redirected locations.");
        sourceId = dir->identity();
        std::vector<Local::Handle> pins;
        if (!pin(*dir, QLatin1String(manifestName), maxManifest, pins))
            return fail("The picture range index is missing, oversized, busy, or not an ordinary local file.");
        auto const bytes = read(pins.front(), 0);
        if (bytes.isEmpty())
            return fail("The picture range index could not be read unchanged.");
        auto parsed = parse(bytes, issue);
        if (!parsed)
            return std::nullopt;

        // Pin and measure ALL data before passing any input bytes to the PNG reader.
        inputs.front().digest = fingerprint(bytes);
        quint64 remaining = maxPngBytes;
        for (QString const& name : parsed->pictures) {
            if (!pin(*dir, name, std::min(remaining, maxOnePng), pins)) {
                issue = tr("Could not safely read %1. Pictures must be ordinary local files within the 64 MiB PNG total.").arg(name);
                return std::nullopt;
            }
            remaining -= inputs.back().stamp.size;
        }
        if (sound == SoundFiles::Include && parsed->contents.audio) {
            auto const& audio = *parsed->contents.audio;
            quint64 const size = 44 + quint64(audio.samples) * quint64(audio.channels) * 2;
            if (!pin(*dir, QLatin1String(waveName), size, pins) || inputs.back().stamp.size != size)
                return fail("The listed soundtrack WAV is missing, changed, or not an ordinary local file with the listed size.");
        }
        return Opened{std::move(*dir), std::move(pins), std::move(*parsed)};
    }

    bool current(Opened const& opened) const
    {
        auto const rootInfo = Local::inspect(opened.directory.leaf(), true);
        if (!rootInfo || rootInfo->id != sourceId || opened.pins.size() != inputs.size())
            return false;
        for (size_t i = 0; i < inputs.size(); ++i)
            if (Local::inspect(opened.pins[i], false) != inputs[i].stamp || !defaultStream(opened.pins[i]))
                return false;
        return !reviewed(opened.pins.front(), 0).isEmpty();
    }
};
#endif
} // namespace

struct Plan::Data
#ifdef Q_OS_WIN
    : ClosedInputs
#endif
{
    Contents contents;
    QString leaf;
    QString published;

#ifdef Q_OS_WIN
    std::optional<Local::Path> destination;
    Local::Identity destinationId;
    std::optional<Local::Identity> activeId;

    Result verify(QString const& path, Progress const& step, QString& issue)
    {
        auto const fail = [&](char const* message) { issue = tr(message); return Result::Failed; };
        auto source = open(path, SoundFiles::Include, issue);
        if (!source)
            return Result::Failed;
        auto* const parsed = &source->index;
        auto const& pins = source->pins;
        int const total = int(parsed->pictures.size()) + (parsed->contents.audio ? 1 : 0);
        auto const work = tr("Checking the picture range files...");
        if (!step(0, total + 1, work))
            return Result::Cancelled;
        if (auto const& audio = parsed->contents.audio) {
            auto const pcm = read(pins.back(), pins.size() - 1);
            if (!checkedWave(pcm, *audio))
                return fail("The soundtrack WAV does not match the exact PCM format, length or silence in the index.");
            inputs.back().digest = fingerprint(pcm);
        }
        for (qsizetype i = 0; i < parsed->pictures.size(); ++i) {
            if (!step(int(i) + 1, total + 1, work))
                return Result::Cancelled;
            size_t const at = size_t(i) + 1;
            auto const png = read(pins[at], at);
            if (checkedPicture(png, parsed->contents.size).isNull()) {
                issue = tr("%1 is not an intact, native-size 8-bit sRGB PNG from the picture range exporter.").arg(inputs[at].name);
                return Result::Failed;
            }
            inputs[at].digest = fingerprint(png);
        }
        if (!step(total + 1, total + 1, work))
            return Result::Cancelled;
        contents = std::move(parsed->contents);
        leaf = QStringLiteral("Storyboard_Reference_%1-%2").arg(contents.frames.first().label).arg(contents.frames.last().label);
        return Result::Complete;
    }

    bool excluded(Local::Directory const& output) const
    {
        auto const has = [&](Local::Identity id) {
            return std::find(output.ids.cbegin(), output.ids.cend(), id) != output.ids.cend();
        };
        return has(sourceId) || (activeId && has(*activeId));
    }

    QString select(QString const& parent, QString const& activeScene)
    {
        destination.reset();
        activeId.reset();
        auto path = Local::absolute(parent);
        if (!path || path->parts.isEmpty())
            return tr("Choose a parent folder on an ordinary local Windows NTFS drive.");
        auto const dir = Local::directory(*path, FILE_TRAVERSE | FILE_ADD_SUBDIRECTORY);
        if (!dir)
            return tr("The chosen parent is missing, linked, redirected, or does not allow a new folder.");
        if (auto active = Local::absolute(activeScene); active && active->parts.size() > 1) {
            active->parts.removeLast();
            QString const existing = active->text();
            if (path->text().compare(existing, Qt::CaseInsensitive) == 0
                || path->text().startsWith(existing + u'/', Qt::CaseInsensitive))
                return tr("Choose a parent outside the open scene's folder.");
            if (auto const original = Local::directory(*active))
                activeId = original->identity();
        }
        if (excluded(*dir))
            return tr("Choose a parent outside the picture range and the open scene's folder.");
        if (!Local::absent(dir->leaf(), leaf))
            return tr("That reference scene folder already exists or cannot be checked. Choose another parent. Nothing is replaced.");
        destinationId = dir->identity();
        destination = std::move(path);
        return {};
    }

    Result publish(Progress const& step, QString& issue)
    {
        auto const fail = [&](char const* message) { issue = tr(message); return Result::Failed; };
        auto const work = tr("Preparing the embedded pictures...");
        if (!destination || contents.frames.isEmpty() || !step(0, 1, work))
            return Result::Cancelled;
        auto const parent = Local::directory(*destination, FILE_TRAVERSE | FILE_ADD_SUBDIRECTORY);
        if (!parent || parent->identity() != destinationId || excluded(*parent) || !Local::absent(parent->leaf(), leaf))
            return fail("The chosen destination changed or its output name is taken. Nothing was replaced.");
        auto const dir = Local::directory(root);
        if (!dir || dir->identity() != sourceId)
            return fail("The picture range folder changed. Open the index again.");
        std::vector<Local::Handle> pins;
        for (auto const& expected : inputs) {
            auto held = Local::openAt(dir->leaf(), expected.name, false, FILE_READ_DATA);
            if (Local::inspect(held, false) != expected.stamp || !defaultStream(held))
                return fail("A reviewed picture range file changed or is unavailable. Open the index again.");
            pins.push_back(std::move(held));
        }
        if (reviewed(pins.front(), 0).isEmpty())
            return fail("The reviewed index changed. Open the index again.");

        QByteArray audio;
        if (contents.audio) {
            audio = reviewed(pins.back(), pins.size() - 1);
            if (audio.isEmpty())
                return fail("The reviewed WAV changed. Open the index again.");
        }
        Scene reference;
        reference.width = contents.size.width();
        reference.height = contents.size.height();
        reference.fps = contents.fps;
        reference.background = Qt::transparent;
        int const count = int(contents.frames.size());
        reference.setFrameCount(count);
        // The blank Drawing made by Scene starts at its default HD centre and may use the current
        // workstation's default colour-space name. This independent scene uses its own frame and sRGB.
        reference.layers.first().pivot = QPointF(reference.width / 2.0, reference.height / 2.0);
        reference.layers.first().colourSpace.clear();
        int const at = reference.addLayer(tr("Storyboard Pictures"), 0);
        auto& layer = reference.layers[at];
        layer.bitmap = true;
        layer.locked = true;
        layer.colourSpace = QStringLiteral("sRGB");
        layer.drawings.reserve(count);
        for (int i = 0; i < count; ++i) {
            if (!step(i, count, work))
                return Result::Cancelled;
            size_t const input = size_t(i) + 1;
            auto const png = reviewed(pins[input], input);
            auto image = checkedPicture(png, contents.size);
            if (image.isNull()) {
                issue = tr("%1 changed or could not be verified again.").arg(inputs[input].name);
                return Result::Failed;
            }
            Drawing drawing;
            drawing.name = QString::number(contents.frames[i].label);
            Picture picture;
            picture.image = std::move(image);
            picture.size = contents.size;
            picture.painted = true;
            picture.sheet = Drawing::LineSheet;
            picture.label = tr("Storyboard frame %1").arg(contents.frames[i].label);
            drawing.pictures.append(std::move(picture));
            layer.drawings.append(std::move(drawing));
            layer.cells[i] = i;
        }
        int const soundtrack = contents.audio ? reference.addLayer(tr("Storyboard Soundtrack"), 0, Layer::Sound) : -1;
        auto json = reference.toJson();
        if (soundtrack >= 0) {
            auto layers = json["layers"].toArray();
            auto track = layers.at(soundtrack).toObject();
            // The stock sound layer uses the complete file at frame zero with no trim or effects.
            // Only its new relative location is recorded. There is no source or staging fallback.
            track.remove("soundFile");
            track["soundRelative"] = QLatin1String(relativeWave);
            layers.replace(soundtrack, track);
            json["layers"] = layers;
        }

        auto split = SceneProject::split(json, leaf, {}, false);
        auto const sceneName = leaf + QStringLiteral(".ecl");
        split.files.insert(sceneName, QJsonDocument(json).toJson(QJsonDocument::Compact));
        split.files.insert(leaf + QStringLiteral(".elements"), QJsonDocument(split.table).toJson(QJsonDocument::Indented));
        if (!audio.isEmpty())
            split.files.insert(QLatin1String(relativeWave), std::move(audio));
        QString const output = destination->text() + u'/' + leaf + u'/';
        auto const imageFiles = json["imageFiles"].toObject();
        if (imageFiles.size() != count || split.files.size() > 2 * count + 4)
            return fail("The scene writer did not produce the full independent picture layer.");
        for (auto const& v : imageFiles) {
            auto const key = v.toString();
            if (!QByteArrayView(split.files.value(key)).startsWith(pngMagic))
                return fail("The scene writer did not embed a complete PNG for every picture.");
        }
        QSet<QString> unique;
        quint64 remaining = maxPngBytes + maxPcm + 16 * 1024 * 1024;
        for (auto it = split.files.cbegin(); it != split.files.cend(); ++it) {
            auto const parts = it.key().split(u'/');
            if (output.size() + it.key().size() > Local::maxPath || it.value().isEmpty() || quint64(it.value().size()) > remaining
                || !std::all_of(parts.cbegin(), parts.cend(), Local::ordinaryName) || unique.contains(it.key().toCaseFolded()))
                return fail("A generated file name, size, or destination path is not supported. Try a shorter range or parent path.");
            unique.insert(it.key().toCaseFolded());
            remaining -= quint64(it.value().size());
        }
        // Do not hold the decoded frames while publishing their finished, bounded scene files.
        reference.layers.clear();
        json = {};
        auto const writing = tr("Writing the independent reference scene...");
        int const total = int(split.files.size());
        if (!step(0, total + 1, writing))
            return Result::Cancelled;
        Local::StagedFolder stage(parent->leaf(), QStringLiteral(".eclipse-reference-"));
        auto const cleanup = [&](Result result, QString message) {
            if (!stage.discard()) {
                result = Result::Failed;
                if (!message.isEmpty())
                    message += u'\n';
                message += tr("No scene folder was published. The temporary folder %1 could not be fully removed.").arg(stage.name());
            }
            issue = message;
            return result;
        };
        if (!stage.isValid())
            return cleanup(Result::Failed, tr("Could not create an owned temporary folder in the chosen parent."));
        int done = 0;
        for (auto it = split.files.cbegin(); it != split.files.cend(); ++it) {
            if (done && !step(done, total + 1, writing))
                return cleanup(Result::Cancelled, {});
            if (!stage.addFolderFile(it.key(), it.value()))
                return cleanup(Result::Failed, tr("Could not write the complete reference scene. Nothing was published."));
            ++done;
        }
        if (!step(total + 1, total + 1, tr("Checking the new scene before publishing...")))
            return cleanup(Result::Cancelled, {});
        for (size_t i = 0; i < pins.size(); ++i)
            if (reviewed(pins[i], i).isEmpty() || !defaultStream(pins[i]))
                return cleanup(Result::Failed, tr("A source file changed while preparing the scene. Nothing was published."));
        if (!Local::inspect(parent->leaf(), true) || !stage.publish(parent->leaf(), leaf))
            return cleanup(Result::Failed, tr("The new scene could not be published. Nothing was replaced."));
        published = output + sceneName;
        return Result::Complete;
    }
#endif
};

Plan::Plan() : m_data(std::make_unique<Data>()) {}
Plan::~Plan() = default;

Result Plan::verify(QString const& manifest, Progress const& progress, QString& issue)
{
    m_data = std::make_unique<Data>();
    issue.clear();
#ifdef Q_OS_WIN
    return m_data->verify(manifest, progress, issue);
#else
    Q_UNUSED(manifest);
    Q_UNUSED(progress);
    issue = tr("Preparing a Storyboard reference scene currently requires a local Windows NTFS folder.");
    return Result::Failed;
#endif
}

Contents const& Plan::contents() const { return m_data->contents; }
QString Plan::folderName() const { return m_data->leaf; }
QString Plan::output() const { return m_data->published; }

QString Plan::selectParent(QString const& parent, QString const& activeScene)
{
#ifdef Q_OS_WIN
    return m_data->select(parent, activeScene);
#else
    Q_UNUSED(parent);
    Q_UNUSED(activeScene);
    return tr("Choose an ordinary local Windows NTFS folder.");
#endif
}

Result Plan::publish(Progress const& progress, QString& issue)
{
    issue.clear();
#ifdef Q_OS_WIN
    return m_data->publish(progress, issue);
#else
    Q_UNUSED(progress);
    issue = tr("Preparing a Storyboard reference scene currently requires a local Windows NTFS folder.");
    return Result::Failed;
#endif
}


struct Comparison::Data {
    Contents contents;
    QVector<qint64> changes;

#ifdef Q_OS_WIN
    struct Side {
        ClosedInputs source;
        std::optional<ClosedInputs::Opened> opened;
    };
    std::array<Side, 2> sides;

    bool stillCurrent() const
    {
        return std::all_of(sides.cbegin(), sides.cend(), [](Side const& side) {
            return side.opened && side.source.current(*side.opened);
        });
    }

    std::array<QImage, 2> readPair(int row, bool reviewed, QString& issue, QImage* originalB = nullptr)
    {
        std::array<QImage, 2> pair;
        size_t const at = size_t(row) + 1;
        for (size_t i = 0; i < sides.size(); ++i) {
            auto& side = sides[i];
            auto const& pin = side.opened->pins[at];
            auto const png = reviewed ? side.source.reviewed(pin, at) : side.source.read(pin, at);
            auto decoded = checkedPicture(png, contents.size);
            auto image = decoded.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            if (image.isNull()) {
                issue = tr("%1: %2 changed or is not an intact native-size 8-bit sRGB picture.")
                    .arg(i == 0 ? tr("A") : tr("B"), side.source.inputs[at].name);
                return {};
            }
            if (!reviewed)
                side.source.inputs[at].digest = ClosedInputs::fingerprint(png);
            if (i == 1 && originalB)
                *originalB = std::move(decoded);
            pair[i] = std::move(image);
        }
        return pair;
    }

    static qint64 difference(QImage const& a, QImage const& b)
    {
        qint64 changed = 0;
        for (int y = 0; y < a.height(); ++y) {
            auto const* first = reinterpret_cast<QRgb const*>(a.constScanLine(y));
            auto const* second = reinterpret_cast<QRgb const*>(b.constScanLine(y));
            for (int x = 0; x < a.width(); ++x)
                changed += first[x] != second[x];
        }
        return changed;
    }

    struct Update {
        QSize size;
        double fps;
        QVector<QImage> const& stored;
        QVector<QImage> replacements;
    };

    Result scan(std::array<QString, 2> const& manifests, Progress const& step, QString& issue, Update* update = nullptr)
    {
        auto const work = tr("Checking the two picture range indexes...");
        if (!step(0, 1, work))
            return Result::Cancelled;
        for (size_t i = 0; i < sides.size(); ++i) {
            auto& side = sides[i];
            side.opened = side.source.open(manifests[i], SoundFiles::Ignore, issue);
            if (!side.opened) {
                issue = tr("%1: %2").arg(i == 0 ? tr("A") : tr("B"), issue);
                return Result::Failed;
            }
        }

        auto const& a = sides[0].opened->index.contents;
        auto const& b = sides[1].opened->index.contents;
        auto const fail = [&](char const* text) { issue = tr(text); return Result::Failed; };
        if (a.frames.size() != b.frames.size() || a.frames.first().label != b.frames.first().label
            || a.frames.last().label != b.frames.last().label)
            return fail("A and B must cover the same displayed frames, not just the same number of pictures.");
        if (a.size != b.size || a.fps != b.fps)
            return fail("A and B must have the same pixel dimensions and frame rate. No scaling or retiming is done.");
        if (a.frames != b.frames)
            return fail("The scene or panel positions, panel-relative frames, or dissolve boundaries differ. Export the same timing in both revisions.");
        if (update && (a.size != update->size || a.fps != update->fps || a.frames.size() != update->stored.size()))
            return fail("The index does not match the selected reference's exact native size, frame rate and number of local frames.");

        contents = a;
        contents.audio.reset();
        int const count = int(contents.frames.size());
        if (update)
            update->replacements.resize(count);
        for (int i = 0; i < count; ++i) {
            if (!step(i, count + 1, tr("Comparing displayed frame %1...").arg(contents.frames[i].label)))
                return Result::Cancelled;
            QImage originalB;
            auto const pair = readPair(i, false, issue, update ? &originalB : nullptr);
            if (pair[0].isNull())
                return Result::Failed;
            qint64 const changed = difference(pair[0], pair[1]);
            changes.append(changed);
            if (update) {
                auto const old = update->stored[i].convertToFormat(QImage::Format_ARGB32_Premultiplied);
                if (old.isNull() || old.size() != a.size || difference(old, pair[0])) {
                    issue = tr("The selected layer does not match A at local frame %1 (displayed frame %2). Nothing was changed.")
                        .arg(i + 1).arg(a.frames[i].label);
                    return Result::Failed;
                }
                if (changed)
                    update->replacements[i] = std::move(originalB);
            }
        }
        if (!step(count + 1, count + 1, tr("Checking the compared sources...")))
            return Result::Cancelled;
        if (!stillCurrent())
            return fail("A picture range changed during comparison. Choose the two indexes again.");
        if (update && std::none_of(changes.cbegin(), changes.cend(), [](qint64 n) { return n != 0; }))
            return fail("A and B have identical pictures. Nothing was changed.");
        return Result::Complete;
    }
#endif
};

Comparison::Comparison() : m_data(std::make_unique<Data>()) {}
Comparison::~Comparison() = default;

Result Comparison::scan(std::array<QString, 2> const& manifests, Progress const& progress, QString& issue)
{
    m_data = std::make_unique<Data>();
    issue.clear();
#ifdef Q_OS_WIN
    auto result = std::make_unique<Data>();
    auto const status = result->scan(manifests, progress, issue);
    if (status == Result::Complete)
        m_data = std::move(result);
    return status;
#else
    Q_UNUSED(manifests);
    Q_UNUSED(progress);
    issue = tr("Comparing Storyboard revisions currently requires ordinary local Windows NTFS files.");
    return Result::Failed;
#endif
}

Result Comparison::scanUpdate(std::array<QString, 2> const& manifests, QSize size, double fps, QVector<QImage> const& stored,
                              QVector<QImage>& replacements, Progress const& progress, QString& issue)
{
    m_data = std::make_unique<Data>();
    issue.clear();
    replacements.clear();
#ifdef Q_OS_WIN
    auto result = std::make_unique<Data>();
    Data::Update update{size, fps, stored, {}};
    auto const status = result->scan(manifests, progress, issue, &update);
    if (status == Result::Complete) {
        replacements = std::move(update.replacements);
        m_data = std::move(result);
    }
    return status;
#else
    Q_UNUSED(manifests);
    Q_UNUSED(size);
    Q_UNUSED(fps);
    Q_UNUSED(stored);
    Q_UNUSED(progress);
    issue = tr("Updating Storyboard reference pictures currently requires ordinary local Windows NTFS files.");
    return Result::Failed;
#endif
}

Result Comparison::validateUpdateSources(Progress const& progress, QString& issue) const
{
    issue.clear();
#ifdef Q_OS_WIN
    auto const& data = *m_data;
    if (!data.changes.isEmpty() && data.stillCurrent()) {
        int const count = int(data.contents.frames.size());
        for (int i = 0; i < count; ++i) {
            if (!progress(i, count, tr("Rechecking displayed frame %1...").arg(data.contents.frames[i].label)))
                return Result::Cancelled;
            size_t const at = size_t(i) + 1;
            for (auto const& side : data.sides)
                if (side.source.reviewed(side.opened->pins[at], at).isEmpty()) {
                    issue = tr("A picture changed after the comparison. Nothing was updated.");
                    return Result::Failed;
                }
        }
        if (data.stillCurrent())
            return Result::Complete;
    }
#else
    Q_UNUSED(progress);
#endif
    issue = tr("A compared picture range changed or is no longer available. Nothing was updated.");
    return Result::Failed;
}

Contents const& Comparison::contents() const { return m_data->contents; }
QVector<qint64> const& Comparison::changedPixels() const { return m_data->changes; }

std::array<QImage, 2> Comparison::pictures(int row, QString& issue) const
{
    issue.clear();
#ifdef Q_OS_WIN
    if (row >= 0 && row < m_data->changes.size() && m_data->stillCurrent())
        return m_data->readPair(row, true, issue);
#else
    Q_UNUSED(row);
#endif
    issue = tr("A compared picture range changed or is no longer available. Choose the indexes again.");
    return {};
}

} // namespace storyboard_reference
