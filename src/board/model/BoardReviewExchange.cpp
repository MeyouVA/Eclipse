#include "board/model/BoardReviewExchange.h"

#include "board/model/BoardDocument.h"
#include "model/scene/SceneWriteParts.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace BoardReviewExchange {
namespace {
constexpr char header[] = "ECLIPSE-REVIEW-MARKS 1";
constexpr qint64 artBudget = 64 * 1024 * 1024;

QString tr(char const* text)
{
    return QCoreApplication::translate("BoardReviewExchange", text);
}

bool hex(QStringView text, qsizetype size)
{
    return text.size() == size && std::all_of(text.cbegin(), text.cend(), [](QChar c) {
        return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f');
    });
}

QByteArray token(Status status)
{
    switch (status) {
    case Status::NeedsRevision: return "needs-revision";
    case Status::ReadyForReview: return "ready-for-review";
    case Status::Approved: return "approved";
    case Status::NotMarked: break;
    }
    return {};
}

std::optional<Status> status(QByteArrayView token)
{
    if (token == "needs-revision")
        return Status::NeedsRevision;
    if (token == "ready-for-review")
        return Status::ReadyForReview;
    if (token == "approved")
        return Status::Approved;
    return std::nullopt;
}

void add(QCryptographicHash& digest, QJsonArray const& record)
{
    QByteArray const bytes = QJsonDocument(record).toJson(QJsonDocument::Compact);
    digest.addData(QByteArray::number(bytes.size()));
    digest.addData(":");
    digest.addData(bytes);
}

bool completeNumbers(QJsonValue const& value)
{
    if (value.isArray()) {
        auto const list = value.toArray();
        return std::all_of(list.cbegin(), list.cend(), completeNumbers);
    }
    if (value.isObject()) {
        auto const map = value.toObject();
        for (auto const& inside : map)
            if (!completeNumbers(inside))
                return false;
    }
    return !value.isNull();
}

bool hasTexture(QVector<Stroke> const& strokes)
{
    return std::any_of(strokes.cbegin(), strokes.cend(), [](Stroke const& stroke) { return stroke.texture != 0; });
}

std::optional<QString> pixelDigest(QImage const& image)
{
    auto const format = image.pixelFormat();
    if (image.isNull() || image.depth() > 32 || image.devicePixelRatioF() != 1.0
        || std::max({format.redSize(), format.greenSize(), format.blueSize(), format.alphaSize()}) > 8
        || image.format() == QImage::Format_Grayscale16
        || (image.colorSpace().isValid() && image.colorSpace() != QColorSpace(QColorSpace::SRgb)))
        return std::nullopt;
    // Canonical straight RGBA bytes in a fixed byte order: no PNG encoder, profile lookup, or source file.
    auto const rgba = image.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull())
        return std::nullopt;
    QCryptographicHash digest(QCryptographicHash::Sha256);
    add(digest, {rgba.width(), rgba.height()});
    for (int y = 0; y < rgba.height(); ++y)
        digest.addData(QByteArrayView(reinterpret_cast<char const*>(rgba.constScanLine(y)), qsizetype(rgba.width()) * 4));
    return QString::fromLatin1(digest.result().toHex());
}

std::optional<QJsonObject> artwork(BoardLayer const& layer, QHash<qint64, QString>& pixels)
{
    Drawing const& drawing = layer.drawing;
    if (!drawing.rig.isEmpty())
        return std::nullopt;
    for (int sheet = 0; sheet < Drawing::SheetCount; ++sheet) {
        if (hasTexture(drawing.strokesOf(sheet)))
            return std::nullopt;
        for (auto const& fill : drawing.fillsOf(sheet))
            if (fill.texture || hasTexture(fill.contours))
                return std::nullopt;
    }
    QHash<qint64, QString> images;
    for (auto const& picture : drawing.pictures) {
        if (picture.linked || picture.ownProfile || !picture.colourSpace.isEmpty())
            return std::nullopt;
        qint64 const key = picture.image.cacheKey();
        auto known = pixels.constFind(key);
        if (known == pixels.cend()) {
            auto const dot = pixelDigest(picture.image);
            if (!dot)
                return std::nullopt;
            known = pixels.insert(key, *dot);
        }
        images.insert(key, *known);
    }
    QJsonObject unused;
    auto art = scene_write::drawingToJson(drawing, {}, unused, images);
    if (!unused.isEmpty() || !completeNumbers(art))
        return std::nullopt;
    art.remove("name");
    art.remove("scanInfo");
    if (art.contains("pictures")) {
        auto pictures = art["pictures"].toArray();
        for (qsizetype n = 0; n < pictures.size(); ++n) {
            auto p = pictures[n].toObject();
            p.remove("file"); // inert provenance of an already embedded picture, not part of the picture
            pictures[n] = p;
        }
        art["pictures"] = pictures;
    }
    return QJsonObject{{"bitmap", layer.kind == BoardLayer::Kind::Bitmap}, {"visible", layer.visible},
                       {"locked", layer.locked}, {"art", art}};
}

struct Scan {
    QString issue;
    QByteArray digest;
};

Scan scan(BoardProject const& project)
{
    if (project.sound != BoardSound{})
        return {tr("This version exchanges marks for cuts without a soundtrack. It does not open or compare audio files."), {}};
    if (!BoardProject::validFormat(project.width, project.height, project.fps)
        || project.shots.isEmpty() || project.shots.size() > maxPanels)
        return {tr("Choose an ordinary board of up to 512 panels to exchange review marks."), {}};

    QCryptographicHash digest(QCryptographicHash::Sha256);
    digest.addData("Eclipse Storyboard Review Picture Cut 1");
    // Display names, file paths, saved workspace and manual marks are not identities.
    // Captions contribute to the digest only; their contents never go into an exchange file.
    add(digest, {project.width, project.height, project.fps, project.startFrame, QJsonArray::fromStringList(project.captionFields)});
    qsizetype panels = 0;
    qint64 budget = artBudget;
    QHash<qint64, QString> images;
    for (qsizetype s = 0; s < project.shots.size(); ++s) {
        auto const& scene = project.shots[s];
        panels += scene.panels.size();
        if (scene.panels.isEmpty() || panels > maxPanels)
            return {tr("Review exchange is limited to 512 panels with no empty scenes."), {}};
        add(digest, {scene.panels.size(), scene.dissolve});
        for (qsizetype p = 0; p < scene.panels.size(); ++p) {
            auto const& panel = scene.panels[p];
            auto const weight = BoardDocument::panelPickupWeight(panel);
            if (weight < 0 || weight > budget)
                return {tr("This cut has too much artwork for the bounded review exchange."), {}};
            budget -= weight;
            if (!BoardDocument::canPickUpPanel(panel))
                return {tr("Scene %1, Panel %2 contains a linked or unsupported picture. Only self-contained picture cuts can be exchanged.")
                    .arg(s + 1).arg(p + 1), {}};
            QJsonArray cameras, captions, layers;
            int frame = -1;
            for (auto const& key : panel.camera) {
                if (key.frame <= frame || key.frame >= panel.length || !BoardCamera::valid(key.pose))
                    return {tr("This board has an invalid camera key."), {}};
                frame = key.frame;
                cameras.append(QJsonArray{key.frame, key.pose.offset.x(), key.pose.offset.y(), key.pose.zoom, key.pose.rotation});
            }
            for (auto const& caption : panel.captions)
                captions.append(QJsonArray{caption.field, caption.text});
            for (auto const& layer : panel.layers) {
                auto const art = artwork(layer, images);
                if (!art)
                    return {tr("Scene %1, Panel %2 has artwork outside the ordinary embedded 8-bit review scope.").arg(s + 1).arg(p + 1), {}};
                layers.append(*art);
            }
            add(digest, {panel.reviewExchangeId, panel.length, cameras, captions, layers});
        }
    }
    return {{}, digest.result().toHex()};
}

QString noIdentity()
{
    return tr("This board does not have a complete set of distinct review identities. Set up a new review cut, save it, and share that copy before exchanging marks.");
}

bool packetShape(Packet const& packet)
{
    if (!validId(packet.family) || packet.cut.size() != 64 || !hex(QString::fromLatin1(packet.cut), 64)
        || packet.marks.isEmpty() || packet.marks.size() > maxPanels)
        return false;
    QSet<QString> used;
    for (auto const& mark : packet.marks) {
        if (!validId(mark.panelId) || token(mark.status).isEmpty() || used.contains(mark.panelId))
            return false;
        used.insert(mark.panelId);
    }
    return true;
}
}

bool validId(QString const& id)
{
    static const QString zero(32, u'0');
    return hex(id, 32) && id != zero;
}

QString newId() { return QUuid::createUuid().toString(QUuid::Id128); }

bool hasIdentities(BoardProject const& project)
{
    if (!validId(project.reviewExchangeId) || project.shots.isEmpty() || project.shots.size() > maxPanels)
        return false;
    QSet<QString> used;
    for (auto const& scene : project.shots) {
        if (scene.panels.isEmpty() || scene.panels.size() > maxPanels - used.size())
            return false;
        for (auto const& panel : scene.panels) {
            if (!validId(panel.reviewExchangeId) || used.contains(panel.reviewExchangeId))
                return false;
            used.insert(panel.reviewExchangeId);
        }
    }
    return !used.isEmpty();
}

QString setupProblem(BoardProject const& project) { return scan(project).issue; }

QByteArray exportMarks(BoardProject const& project, QString* error)
{
    if (error)
        error->clear();
    auto fail = [error](QString const& reason) -> QByteArray { if (error) *error = reason; return {}; };
    if (!hasIdentities(project))
        return fail(noIdentity());
    auto const cut = scan(project);
    if (!cut.issue.isEmpty())
        return fail(cut.issue);
    QByteArray bytes(header);
    bytes += '\n' + project.reviewExchangeId.toLatin1() + '\n' + cut.digest + '\n';
    bool marked = false;
    for (auto const& scene : project.shots) {
        for (auto const& panel : scene.panels) {
            if (panel.reviewStatus == Status::NotMarked)
                continue;
            auto const code = token(panel.reviewStatus);
            if (code.isEmpty())
                return fail(tr("A panel has an unsupported manual review status."));
            bytes += panel.reviewExchangeId.toLatin1() + ' ' + code + '\n';
            marked = true;
        }
    }
    if (!marked)
        return fail(tr("Mark at least one panel before saving Review Marks. Files never clear another board's marks."));
    return bytes;
}

std::optional<Packet> parse(QByteArray const& bytes, QString* error)
{
    if (error)
        error->clear();
    auto fail = [error]() -> std::optional<Packet> {
        if (error)
            *error = tr("This is not a valid, supported Review Marks file. No marks were changed.");
        return std::nullopt;
    };
    if (bytes.isEmpty() || bytes.size() > maxBytes || !bytes.endsWith('\n'))
        return fail();
    auto const lines = bytes.split('\n');
    if (lines.size() < 5 || lines.size() > maxPanels + 4 || lines[0] != header)
        return fail();
    Packet packet{QString::fromLatin1(lines[1]), lines[2], {}};
    for (qsizetype i = 3; i + 1 < lines.size(); ++i) {
        auto const line = QByteArrayView(lines[i]);
        if (line.size() < 34 || line[32] != ' ')
            return fail();
        auto const which = status(line.sliced(33));
        if (!which)
            return fail();
        packet.marks.append({QString::fromLatin1(line.first(32)), *which});
    }
    return packetShape(packet) ? std::optional<Packet>(std::move(packet)) : fail();
}

Preview inspect(BoardProject const& project, Packet const& packet)
{
    if (!packetShape(packet))
        return {tr("This is not a valid, supported Review Marks file."), {}};
    if (!hasIdentities(project))
        return {noIdentity(), {}};
    if (packet.family != project.reviewExchangeId)
        return {tr("These marks are from a different review cut. Use the saved copy that was set up with the same review identities."), {}};
    auto const cut = scan(project);
    if (!cut.issue.isEmpty())
        return {cut.issue, {}};
    if (cut.digest != packet.cut)
        return {tr("The picture cut is different. Its panels, artwork, captions, camera or timing changed; no marks will be applied."), {}};
    QHash<QString, Status> proposals;
    for (auto const& mark : packet.marks)
        proposals.insert(mark.panelId, mark.status);

    Preview preview;
    for (int s = 0; s < project.shots.size(); ++s) {
        auto const& scene = project.shots[s];
        for (int p = 0; p < scene.panels.size(); ++p) {
            auto const& local = scene.panels[p];
            auto const found = proposals.constFind(local.reviewExchangeId);
            if (found == proposals.cend())
                continue;
            Status const proposed = *found;
            auto const action = local.reviewStatus == Status::NotMarked ? Row::Action::Apply
                : local.reviewStatus == proposed ? Row::Action::AlreadySet : Row::Action::KeepLocal;
            preview.rows.append({s, p, local.reviewExchangeId, local.reviewStatus, proposed, action});
            proposals.remove(local.reviewExchangeId);
        }
    }
    if (!proposals.isEmpty())
        return {tr("The file identifies a panel that is not in this cut. No marks will be applied."), {}};
    return preview;
}

} // namespace BoardReviewExchange
