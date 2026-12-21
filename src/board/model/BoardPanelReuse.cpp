// Eclipse - make an independent editable copy of a self-contained Storyboard panel.
#include "board/model/BoardDocument.h"
#include "board/model/BoardProjectJson.h"

#include <utility>

bool BoardDocument::canPickUpPanel(BoardPanel const& item)
{
    if (!item.image.isEmpty() || item.length < 1 || item.length > 1000000)
        return false;
    for (auto const& layer : item.layers)
        if (layer.name.trimmed().isEmpty() || !BoardProjectJson::supportedDrawing(layer.drawing))
            return false;
    return true;
}

QString BoardDocument::panelCopyInsertionBlock(int shot, int anchor, bool after, BoardPanel const& item) const
{
    if (m_path.isEmpty() || !hasPanel(shot, anchor))
        return tr("Choose an existing panel as the insertion point.");
    if (!canPickUpPanel(item))
        return tr("Only self-contained editable panels can be inserted from the tray.");
    if (!appendPanelAllowed(item.length))
        return tr("This board cannot fit another panel of this duration.");
    for (auto const& caption : item.captions)
        if (!m_project.captionFields.contains(caption.field, Qt::CaseSensitive))
            return tr("The destination needs the same caption field “%1” before inserting this panel.").arg(caption.field);

    auto const& target = m_project.shots[shot];
    int const at = anchor + int(after);
    // Inserting before the lead panel could either replace the subject of the
    // dissolve or make a dissolved lead longer than its former one-frame cut.
    if (at == 0 && shot > 0 && target.dissolve > 1
        && (item.length > 1 || target.panels.first().length > 1))
        return tr("Inserting here would change the incoming dissolve. Choose another position.");
    if (at == target.panels.size() && shot + 1 < m_project.shots.size()) {
        auto const& following = m_project.shots[shot + 1];
        if (!following.panels.isEmpty() && qMin(following.dissolve, following.panels.first().length) > 1)
            return tr("Inserting here would change the artwork used by the next scene's dissolve. Choose another position.");
    }
    return {};
}

int BoardDocument::insertPanelCopy(int shot, int anchor, bool after, BoardPanel const& item, QString* error)
{
    QString const blocked = panelCopyInsertionBlock(shot, anchor, after, item);
    if (!blocked.isEmpty()) {
        if (error)
            *error = blocked;
        return -1;
    }
    auto next = m_project;
    BoardPanel copy = item;
    copy.reviewStatus = BoardPanel::ReviewStatus::NotMarked;
    copy.reviewNote.clear();
    copy.reviewCues.clear();
    renewPanelReviewIdentity(copy);
    for (auto& layer : copy.layers) {
        // Authored content and relationships stay exact; editor identities
        // must be independent even when inserting back into the same board.
        layer.drawing.editIdentity = nextDrawingIdentity();
        layer.drawing.renewPointIdentities();
    }
    int const at = anchor + int(after);
    next.shots[shot].panels.insert(at, std::move(copy));
    if (next.toBytes(error).isEmpty())
        return -1;
    apply(std::move(next), tr("Insert Panel From Tray"));
    return at;
}
