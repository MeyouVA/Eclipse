// Eclipse - named Node View viewpoints, saved with the scene's view state.
#include "animation/ui/views/NodeView.h"
#include "animation/ui/window/ElidedLabel.h"
#include "model/document/Commands.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QListWidget>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSet>
#include <QVBoxLayout>

#include <cmath>
#include <utility>

namespace {
constexpr double kMaxBookmarkCoordinate = 1.0e9;

bool validCentre(QPointF const& point)
{
    return std::abs(point.x()) <= kMaxBookmarkCoordinate && std::abs(point.y()) <= kMaxBookmarkCoordinate;
}
}

QString NodeView::bookmarkNameKey(QString const& name)
{
    return name.normalized(QString::NormalizationForm_C).toCaseFolded();
}

bool NodeView::validBookmarkName(QString const& name)
{
    return !name.isEmpty() && name.size() <= kMaxBookmarkName
        && std::none_of(name.cbegin(), name.cend(), [](QChar c) {
            auto const kind = c.category();
            return kind == QChar::Other_Control || kind == QChar::Separator_Line || kind == QChar::Separator_Paragraph;
        });
}

QJsonArray NodeView::bookmarksState() const
{
    QJsonArray entries;
    for (ViewBookmark const& bookmark : m_bookmarks) {
        QJsonObject item{{"name", bookmark.name}, {"group", bookmark.group}, {"wired", bookmark.wired}, {"zoom", bookmark.zoom},
                         {"x", bookmark.centre.x()}, {"y", bookmark.centre.y()}};
        if (bookmark.missing)
            item["missing"] = true;
        entries.append(item);
    }
    return entries;
}

void NodeView::loadBookmarks()
{
    ++m_bookmarkSession;
    m_bookmarks.clear();
    QJsonObject const& state = m_document->scene().uiState;
    if (state["version"].toInt() != 1)
        return;
    QSet<QString> names;
    QJsonArray const entries = state["nodeViewBookmarks"].toArray();
    for (qsizetype i = 0; i < std::min(entries.size(), qsizetype(kMaxBookmarks * 2)) && m_bookmarks.size() < kMaxBookmarks; ++i) {
        QJsonObject const item = entries.at(i).toObject();
        QString const name = item["name"].toString().trimmed();
        QString const key = bookmarkNameKey(name);
        QPointF const centre(item["x"].toDouble(kMaxBookmarkCoordinate + 1), item["y"].toDouble(kMaxBookmarkCoordinate + 1));
        double const zoom = item["zoom"].toDouble();
        int const group = item["group"].toInt(-1);
        if (!validBookmarkName(name) || names.contains(key) || !validCentre(centre)
            || !std::isfinite(zoom) || zoom < kMinZoom || zoom > kMaxZoom || group < 0 || !item["wired"].isBool())
            continue;
        names.insert(key);
        m_bookmarks << ViewBookmark{name, centre, zoom, group, item["wired"].toBool(), item["missing"].toBool()};
    }
    retireMissingBookmarks();
}

bool NodeView::bookmarkGroupExists(ViewBookmark const& bookmark) const
{
    if (bookmark.group == 0)
        return true;
    Scene const& scene = m_document->scene();
    if (bookmark.wired) {
        auto const* group = scene.graph.node(bookmark.group);
        return group && group->kind == GraphNode::Group;
    }
    int const at = scene.layerIndex(bookmark.group);
    return at >= 0 && scene.layers[at].kind == Layer::Group;
}

void NodeView::retireMissingBookmarks()
{
    if (m_document->insideSymbol())
        return;
    // A removed group must not become a new bookmark target when its numeric ID is reused.
    for (ViewBookmark& bookmark : m_bookmarks)
        if (!bookmark.missing && !bookmarkGroupExists(bookmark))
            bookmark.missing = true;
}

QPointF NodeView::bookmarkAnchor() const
{
    QRectF const path = graphMode() ? graphPathRect() : pathRect();
    double const bottom = std::max(1, m_navigation->geometry().top());
    double const top = std::clamp(path.bottom(), 0.0, bottom - 1.0);
    return QPointF(width() / 2.0, (top + bottom) / 2.0);
}

void NodeView::showBookmarkDialog()
{
    if (m_bookmarkDialogOpen || m_document->insideSymbol() || m_drag != DragNone)
        return;
    QScopedValueRollback const open(m_bookmarkDialogOpen, true);
    quint64 const session = m_bookmarkSession;
    auto const live = [this, session] { return session == m_bookmarkSession; };
    auto const available = [this](ViewBookmark const& bookmark) {
        return !bookmark.missing && bookmark.wired == graphMode() && bookmarkGroupExists(bookmark);
    };

    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("NodeViewBookmarksDialog"));
    dialog.setWindowTitle(tr("Node View Bookmarks"));
    auto* const layout = new QVBoxLayout(&dialog);
    auto* const explanation = new QLabel(tr("Save the scene to keep your bookmarks. They store a group, view position and zoom, not artwork or timing."), &dialog);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    auto* const list = new QListWidget(&dialog);
    list->setObjectName(QStringLiteral("NodeBookmarkList"));
    list->setAccessibleName(tr("Saved Node View bookmarks"));
    list->setTextElideMode(Qt::ElideRight);
    layout->addWidget(list, 1);
    auto* const detail = new ElidedLabel(&dialog);
    detail->setObjectName(QStringLiteral("NodeBookmarkLocation"));
    detail->setTextFormat(Qt::PlainText);
    detail->setWidthMode(ElidedLabel::WidthMode::CompactMessage, tr("Bookmark location"));
    layout->addWidget(detail);
    auto* const tools = new QDialogButtonBox(&dialog);
    auto* const add = tools->addButton(tr("Add Current View..."), QDialogButtonBox::ActionRole);
    auto* const rename = tools->addButton(tr("Rename..."), QDialogButtonBox::ActionRole);
    auto* const remove = tools->addButton(tr("Remove"), QDialogButtonBox::ActionRole);
    layout->addWidget(tools);
    auto* const footer = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* const go = footer->addButton(tr("Go To"), QDialogButtonBox::AcceptRole);
    add->setObjectName(QStringLiteral("NodeBookmarkAdd"));
    rename->setObjectName(QStringLiteral("NodeBookmarkRename"));
    remove->setObjectName(QStringLiteral("NodeBookmarkRemove"));
    go->setObjectName(QStringLiteral("NodeBookmarkGo"));
    go->setDefault(true);
    layout->addWidget(footer);
    connect(footer, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(m_document, &Document::resetDone, &dialog, &QDialog::reject);
    connect(m_document, &Document::levelChanged, &dialog, &QDialog::reject);

    auto location = [this](ViewBookmark const& bookmark) {
        if (bookmark.missing)
            return tr("The original group is unavailable.");
        auto const trail = groupTrail(bookmark.wired, bookmark.group);
        QString const path = trail.isEmpty() ? tr("Top") : groupPathText(trail, bookmark.wired);
        QString const mode = bookmark.wired ? tr("Wired graph") : tr("Stacked layers");
        return tr("%1: %2 (%3%)").arg(mode, path).arg(qRound(bookmark.zoom * 100.0));
    };
    auto sync = [&] {
        if (!live() || list->count() != m_bookmarks.size())
            return;
        for (int i = 0; i < list->count(); ++i) {
            auto* const item = list->item(i);
            ViewBookmark const& bookmark = m_bookmarks[i];
            QString const where = location(bookmark);
            item->setToolTip(QStringLiteral("<p>%1</p><p>%2</p>").arg(bookmark.name.toHtmlEscaped(), where.toHtmlEscaped()));
            item->setData(Qt::AccessibleDescriptionRole, where);
        }
        int const row = list->currentRow();
        auto const* bookmark = row < 0 ? nullptr : &m_bookmarks.at(row);
        QString const where = bookmark ? location(*bookmark) : tr("No bookmarks yet. Add the current view.");
        detail->setFullText(where, QStringLiteral("<p>%1</p>").arg(where.toHtmlEscaped()));
        add->setEnabled(m_bookmarks.size() < kMaxBookmarks);
        add->setToolTip(add->isEnabled() ? QString() : tr("Remove a bookmark before adding another."));
        rename->setEnabled(bookmark != nullptr);
        remove->setEnabled(bookmark != nullptr);
        go->setEnabled(bookmark && available(*bookmark));
    };
    for (ViewBookmark const& bookmark : std::as_const(m_bookmarks))
        list->addItem(bookmark.name);
    if (list->count())
        list->setCurrentRow(0);
    sync();
    connect(list, &QListWidget::currentRowChanged, &dialog, sync);
    connect(m_document, &Document::changed, &dialog, sync);

    auto chooseName = [&](int row) -> QString {
        QDialog nameDialog(&dialog);
        nameDialog.setObjectName(QStringLiteral("NodeBookmarkNameDialog"));
        nameDialog.setWindowTitle(row < 0 ? tr("Add View Bookmark") : tr("Rename View Bookmark"));
        auto* const column = new QVBoxLayout(&nameDialog);
        auto* const label = new QLabel(tr("Bookmark name:"), &nameDialog);
        auto* const name = new QLineEdit(row < 0 ? QString() : m_bookmarks.at(row).name, &nameDialog);
        name->setObjectName(QStringLiteral("NodeBookmarkName"));
        name->setAccessibleName(tr("Bookmark name"));
        name->setMaxLength(kMaxBookmarkName);
        label->setBuddy(name);
        column->addWidget(label);
        column->addWidget(name);
        auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &nameDialog);
        column->addWidget(buttons);
        auto const nameTaken = [&](QString const& value) {
            QString const key = bookmarkNameKey(value);
            for (qsizetype i = 0; i < m_bookmarks.size(); ++i)
                if (i != row && bookmarkNameKey(m_bookmarks.at(i).name) == key)
                    return true;
            return false;
        };
        auto const verify = [&] {
            QString const value = name->text().trimmed();
            bool const duplicate = nameTaken(value);
            label->setText(duplicate ? tr("That name is already used.") : tr("Bookmark name:"));
            buttons->button(QDialogButtonBox::Ok)->setEnabled(live() && !duplicate && validBookmarkName(value));
        };
        connect(name, &QLineEdit::textChanged, &nameDialog, verify);
        connect(buttons, &QDialogButtonBox::accepted, &nameDialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &nameDialog, &QDialog::reject);
        connect(&dialog, &QDialog::finished, &nameDialog, &QDialog::reject);
        verify();
        name->selectAll();
        name->setFocus();
        nameDialog.resize(292, nameDialog.sizeHint().height());
        if (nameDialog.exec() != QDialog::Accepted || !live())
            return {};
        QString const value = name->text().trimmed();
        return validBookmarkName(value) && !nameTaken(value) ? value : QString();
    };

    connect(add, &QPushButton::clicked, &dialog, [&] {
        bool const wired = graphMode();
        ViewBookmark bookmark{{}, toGraph(bookmarkAnchor()), m_zoom, wired ? m_graphGroup : m_groupId, wired};
        bool changed = false;
        QObject watch;
        connect(m_document, &Document::changed, &watch, [&changed] { changed = true; });
        bookmark.name = chooseName(-1);
        if (bookmark.name.isEmpty() || !live())
            return;
        if (changed || !available(bookmark) || !validCentre(bookmark.centre)) {
            QMessageBox::information(&dialog, tr("Add View Bookmark"), tr("The view is no longer available. Return to it and try again."));
            return;
        }
        m_bookmarks << bookmark;
        list->addItem(bookmark.name);
        list->setCurrentRow(list->count() - 1);
        list->setFocus();
        sync();
    });
    connect(rename, &QPushButton::clicked, &dialog, [&] {
        int const row = list->currentRow();
        if (!live() || row < 0)
            return;
        QString const name = chooseName(row);
        if (!name.isEmpty() && live()) {
            m_bookmarks[row].name = name;
            list->item(row)->setText(name);
            sync();
        }
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        int const row = list->currentRow();
        if (!live() || row < 0)
            return;
        m_bookmarks.removeAt(row);
        delete list->takeItem(row);
        sync();
    });
    std::optional<ViewBookmark> chosen;
    auto pick = [&] {
        int const row = list->currentRow();
        if (live() && row >= 0 && available(m_bookmarks.at(row))) {
            chosen = m_bookmarks.at(row);
            dialog.accept();
        }
    };
    connect(go, &QPushButton::clicked, &dialog, pick);
    connect(list, &QListWidget::itemActivated, &dialog, pick);
    list->setFocus();
    dialog.resize(410, 306);
    if (dialog.exec() != QDialog::Accepted || !live() || !chosen || !available(*chosen))
        return;
    if (chosen->group != (chosen->wired ? m_graphGroup : m_groupId)) {
        m_portsPicked.clear();
        m_backdropPicked.clear();
        showGroup(chosen->group, chosen->wired);
    }
    restoreView(chosen->zoom, bookmarkAnchor() - chosen->centre * chosen->zoom);
}
