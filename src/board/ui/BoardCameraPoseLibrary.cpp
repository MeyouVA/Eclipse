// Eclipse - a window-local library of sampled Storyboard camera poses.
#include "board/ui/BoardWindow.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenuBar>
#include <QPainter>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <limits>
#include <utility>

#include "actions/manager/ActionManager.h"
#include "actions/theme/Theme.h"
#include "animation/ui/window/ElidedLabel.h"
#include "board/ui/BoardCaptions.h"
#include "board/ui/BoardCameraCanvas.h"
#include "board/ui/BoardFrameNumbers.h"
#include "board/ui/BoardPlayback.h"
#include "board/ui/BoardStage.h"
#include "board/ui/BoardTimeline.h"

namespace {

constexpr int maxPresets = 12;
constexpr int previewWidth = 200;
constexpr int previewHeight = 112;

QLabel* plainLabel(QString const& text, QWidget* parent)
{
    auto* const label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QPixmap cameraSample(BoardProject const& project, QPair<int, int> address, BoardCameraPose const& pose)
{
    QSize const size = QSize(project.width, project.height).scaled(QSize(previewWidth, previewHeight), Qt::KeepAspectRatio)
                           .expandedTo(QSize(1, 1));
    QPixmap picture(size);
    picture.fill(Qt::transparent);
    QPainter painter(&picture);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    painter.scale(double(size.width()) / project.width, double(size.height()) / project.height);
    Canvas::paintFrame(painter, boardPanelScene(project, address.first, address.second, pose), 0);
    painter.end();
    return picture;
}

// Only the open interval between neighboring authored keys can be affected by changing a key.
QPair<int, int> affectedFrames(BoardPanel const& panel, int frame)
{
    auto const& keys = panel.camera;
    qsizetype const at = BoardCamera::lowerKey(keys, frame);
    bool const keyed = at < keys.size() && keys[at].frame == frame;
    qsizetype const after = at + int(keyed);
    return {at > 0 ? keys[at - 1].frame + 1 : 0, after < keys.size() ? keys[after].frame - 1 : panel.length - 1};
}

bool touchesDissolve(BoardProject const& project, QPair<int, int> address, QPair<int, int> range)
{
    auto const [shot, panel] = address;
    auto const& current = project.shots[shot];
    auto const& item = current.panels[panel];
    int const incoming = shot > 0 && panel == 0 ? std::min(item.length, current.dissolve) : 0;
    // The last frame of a dissolve is entirely the new panel; earlier frames mix both.
    if (range.first < incoming - 1)
        return true;
    if (range.second != item.length - 1 || panel + 1 != current.panels.size() || shot + 1 >= project.shots.size())
        return false;
    auto const& next = project.shots[shot + 1];
    // A following dissolve displays the last camera frame of the preceding panel.
    return !next.panels.isEmpty() && std::min(next.dissolve, next.panels.first().length) > 1;
}

}  // namespace

void BoardWindow::buildCameraPoseButton()
{
    auto* const button = new QToolButton(menuBar());
    button->setObjectName(QStringLiteral("BoardCameraPoseButton"));
    button->setAutoRaise(true);
    // A direct click must not leave a focused Inspector edit before the draft check.
    button->setFocusPolicy(Qt::TabFocus);
    button->setText(tr("Camera Poses"));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setIconSize(QSize(16, 16));
    button->setStyleSheet(QStringLiteral("QToolButton { padding: 0px 5px; }"));
    button->setIcon(Theme::icon(ActionManager::defaultDirectory(), QStringLiteral("board/cameraposes")));
    button->setToolTip(tr("Click for Camera Poses. Right-click, or focus and press Menu or Shift+F10, for Camera Move Shelf."));
    button->setAccessibleDescription(tr("Click to open Camera Poses. Right-click or press Menu or Shift+F10 for Camera Move Shelf."));
    button->setAccessibleName(tr("Camera Pose Library"));
    button->setEnabled(false);
    connect(button, &QToolButton::clicked, this, &BoardWindow::showCameraPoseLibrary);
    menuBar()->setCornerWidget(button, Qt::TopRightCorner);
    m_cameraPoseButton = button;
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(button, &QWidget::customContextMenuRequested, this, &BoardWindow::showCameraMoveMenu);
    for (auto const& key : {QKeySequence(Qt::Key_Menu), QKeySequence(QKeyCombination(Qt::ShiftModifier, Qt::Key_F10))}) {
        auto* const shortcut = new QShortcut(key, button);
        shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut, &QShortcut::activated, this, [this, button] { showCameraMoveMenu(QPoint(0, button->height())); });
    }
    connect(&m_document, &BoardDocument::projectAboutToReset, this, [this] { m_cameraMovePresets.clear(); });
    connect(&m_document, &BoardDocument::projectChanged, this, [this, path = QString(), pack = QString()]() mutable {
        if (path != m_document.path() || pack != m_document.packPath()) {
            m_cameraMovePresets.clear();
            path = m_document.path();
            pack = m_document.packPath();
        }
    });
}

void BoardWindow::showCameraPoseLibrary()
{
    if (m_playback->playing()) {
        statusBar()->showMessage(tr("Pause playback before capturing or applying a camera pose."), 5000);
        return;
    }
    if (m_captions->hasUncommittedPanelEdit()) {
        statusBar()->showMessage(tr("Finish the pending panel name or duration edit in the Inspector before opening Camera Pose Library."), 5000);
        return;
    }

    int const projectFrame = m_timeline->frame();
    QPair<int, int> const address = m_selected;
    auto const* span = m_timeline->spanAt(projectFrame);
    auto const* panel = m_document.panel(address.first, address.second);
    if (!span || !panel || address != qMakePair(span->shot, span->panel))
        return;
    int const local = projectFrame - span->start;
    BoardCameraPose const current = BoardCamera::poseAt(panel->camera, local);
    BoardProject const& project = m_document.project();
    QSize const format(project.width, project.height);
    QString const currentName = tr("Current framing");
    QString const sourcePath = m_document.path(), sourcePack = m_document.packPath();

    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("BoardCameraPoseLibraryDialog"));
    dialog.setWindowTitle(tr("Camera Pose Library"));
    auto* const layout = new QVBoxLayout(&dialog);
    QLocale const locale;
    auto* const identity = plainLabel(tr("Scene %1, panel %2. Project frame %3 (panel frame %4).")
        .arg(locale.toString(address.first + 1), locale.toString(address.second + 1),
             locale.toString(BoardFrameNumbers::display(project.startFrame, projectFrame)), locale.toString(local + 1)), &dialog);
    identity->setObjectName(QStringLiteral("BoardCameraPoseTarget"));
    layout->addWidget(identity);
    auto* const names = new ElidedLabel(&dialog);
    names->setObjectName(QStringLiteral("BoardCameraPoseTargetNames"));
    names->setTextFormat(Qt::PlainText);
    names->setWidthMode(ElidedLabel::WidthMode::Readout);
    QString const title = project.shots[address.first].name;
    QString const literalNames = panel->name.isEmpty() ? title : tr("%1 / %2").arg(title, panel->name);
    names->setFullText(literalNames, QStringLiteral("<span>%1</span>").arg(literalNames.toHtmlEscaped()));
    layout->addWidget(names);
    layout->addWidget(plainLabel(tr("Poses stay in this Storyboard window. Previews show this panel's committed artwork without a dissolve."), &dialog));

    auto* const previews = new QHBoxLayout;
    auto preview = [&](char const* id, QString const& heading) {
        auto* const column = new QVBoxLayout;
        auto* const caption = plainLabel(heading, &dialog);
        caption->setAlignment(Qt::AlignHCenter);
        column->addWidget(caption);
        auto* const picture = new QLabel(&dialog);
        picture->setObjectName(QLatin1String(id));
        picture->setTextFormat(Qt::PlainText);
        picture->setAlignment(Qt::AlignCenter);
        picture->setMinimumSize(145, previewHeight);
        picture->setAccessibleName(heading);
        picture->setWordWrap(true);
        column->addWidget(picture);
        previews->addLayout(column, 1);
        return picture;
    };
    auto* const before = preview("BoardCameraPoseBefore", currentName);
    auto* const after = preview("BoardCameraPoseAfter", tr("Preset framing on this panel"));
    auto describe = [&](BoardCameraPose const& pose) {
        auto number = [&](double v) { return locale.toString(v, 'g', std::numeric_limits<double>::max_digits10); };
        return tr("Horizontal offset %1 px; vertical offset %2 px; zoom %3%; rotation %4 degrees.")
            .arg(number(pose.offset.x()), number(pose.offset.y()), number(pose.zoom * 100.0), number(pose.rotation));
    };
    before->setPixmap(cameraSample(project, address, current));
    before->setAccessibleDescription(describe(current));
    before->setToolTip(describe(current));
    layout->addLayout(previews);

    auto* const choice = new QComboBox(&dialog);
    choice->setObjectName(QStringLiteral("BoardCameraPoseChoice"));
    choice->setAccessibleName(tr("Camera pose preset"));
    choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    choice->setMinimumContentsLength(17);
    auto* const remove = new QPushButton(tr("Remove Preset"), &dialog);
    remove->setObjectName(QStringLiteral("BoardCameraPoseRemove"));
    auto* const choices = new QHBoxLayout;
    choices->addWidget(choice, 1);
    choices->addWidget(remove);
    layout->addLayout(choices);

    auto* const name = new QLineEdit(&dialog);
    name->setObjectName(QStringLiteral("BoardCameraPoseName"));
    name->setPlaceholderText(tr("New pose name"));
    name->setAccessibleName(tr("New pose name"));
    name->setMaxLength(48);
    auto* const capture = new QPushButton(tr("Capture Current Pose"), &dialog);
    capture->setObjectName(QStringLiteral("BoardCameraPoseCapture"));
    auto* const entry = new QHBoxLayout;
    entry->addWidget(name, 1);
    entry->addWidget(capture);
    layout->addLayout(entry);

    auto* const status = plainLabel({}, &dialog);
    status->setObjectName(QStringLiteral("BoardCameraPoseStatus"));
    layout->addWidget(status);
    auto* const footer = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* const apply = footer->addButton(tr("Apply Pose as Key"), QDialogButtonBox::ApplyRole);
    apply->setObjectName(QStringLiteral("BoardCameraPoseApply"));
    footer->button(QDialogButtonBox::Close)->setDefault(true);
    layout->addWidget(footer);
    connect(footer, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    bool stale = false;
    int previewed = -2;
    auto stillCurrent = [&] {
        return !stale && !m_playback->playing() && m_selected == address && m_timeline->frame() == projectFrame
            && m_document.path() == sourcePath && m_document.packPath() == sourcePack;
    };
    auto selected = [&] { return choice->currentIndex() - 1; };
    auto editBlock = [&](CameraPosePreset const& preset) -> QString {
        if (!stillCurrent())
            return tr("The project or selected frame changed. Close this window and choose the target again.");
        if (preset.format != format)
            return tr("This preset was captured at %1 × %2. It needs the same camera size.")
                .arg(locale.toString(preset.format.width()), locale.toString(preset.format.height()));
        if (current == preset.pose)
            return tr("This frame already has the preset's framing. No new key is needed.");
        if (m_stage->canvas()->textEntryActive())
            return tr("Use Go to Stage to finish or cancel the text before applying a camera pose.");
        if (m_captions->hasUncommittedPanelEdit())
            return tr("Finish the pending panel name or duration edit in the Inspector before applying a camera pose.");
        if (!m_document.canSetCameraKey(address.first, address.second, local, preset.pose))
            return tr("A camera key cannot be placed on this frame.");
        if (touchesDissolve(m_document.project(), address, affectedFrames(*m_document.panel(address.first, address.second), local)))
            return tr("This key would change the camera framing used in a dissolve. Choose a frame whose interpolation does not reach the dissolve.");
        return {};
    };
    auto refresh = [&] {
        int const row = selected();
        bool const saved = row >= 0 && row < m_cameraPosePresets.size();
        bool const live = stillCurrent();
        auto const* const preset = saved ? &m_cameraPosePresets[row] : nullptr;
        if (previewed != row || !live) {
            previewed = row;
            bool const comparable = preset && preset->format == format && live;
            if (comparable)
                after->setPixmap(cameraSample(m_document.project(), address, preset->pose));
            else
                after->setText(!live ? tr("Target changed") : preset ? tr("Different camera size") : tr("Choose a saved pose"));
            QString const description = comparable ? describe(preset->pose) : after->text();
            after->setAccessibleDescription(description);
            after->setToolTip(comparable ? description : QString());
        }
        QString const proposed = name->text().trimmed();
        bool const duplicate = proposed.compare(currentName, Qt::CaseInsensitive) == 0
            || std::any_of(m_cameraPosePresets.cbegin(), m_cameraPosePresets.cend(), [&](CameraPosePreset const& item) {
                   return item.name.compare(proposed, Qt::CaseInsensitive) == 0;
               });
        QString const refusal = preset ? editBlock(*preset) : QString();
        name->setEnabled(live && m_cameraPosePresets.size() < maxPresets);
        capture->setEnabled(name->isEnabled() && !proposed.isEmpty() && !duplicate);
        remove->setEnabled(saved);
        apply->setEnabled(saved && refusal.isEmpty());
        if (!live)
            status->setText(tr("The project or selected frame changed. Close this window and choose the target again."));
        else if (duplicate)
            status->setText(tr("That name is already used in the pose library."));
        else if (!refusal.isEmpty())
            status->setText(refusal);
        else if (saved) {
            auto const range = affectedFrames(*m_document.panel(address.first, address.second), local);
            status->setText(tr("Apply changes one key. Framing can change on panel frames %1 to %2. Other keys, art and timing stay the same.")
                .arg(locale.toString(range.first + 1), locale.toString(range.second + 1)));
        } else if (m_cameraPosePresets.size() >= maxPresets)
            status->setText(tr("This window has 12 poses. Remove one to capture another."));
        else
            status->setText(tr("Name and capture the current framing, or select a preset to preview it on this panel."));
    };
    auto populate = [&](int index) {
        QSignalBlocker const blocker(choice);
        choice->clear();
        choice->addItem(currentName);
        for (auto const& pose : std::as_const(m_cameraPosePresets))
            choice->addItem(pose.name);
        choice->setCurrentIndex(index);
        previewed = -2;
        refresh();
    };
    auto invalidate = [&] {
        stale = true;
        refresh();
    };
    connect(&m_document, &BoardDocument::projectAboutToReset, &dialog, invalidate);
    connect(&m_document, &BoardDocument::projectChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::playingChanged, &dialog, invalidate);
    connect(m_playback, &BoardPlayback::frameChanged, &dialog, [&](int frame) {
        if (frame != projectFrame)
            invalidate();
    });
    connect(choice, &QComboBox::currentIndexChanged, &dialog, refresh);
    connect(name, &QLineEdit::textChanged, &dialog, refresh);
    connect(capture, &QPushButton::clicked, &dialog, [&] {
        refresh();
        if (!capture->isEnabled())
            return;
        m_cameraPosePresets.push_back({name->text().trimmed(), format, current});
        name->clear();
        populate(int(m_cameraPosePresets.size()));
    });
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        int const row = selected();
        if (row < 0 || row >= m_cameraPosePresets.size())
            return;
        m_cameraPosePresets.removeAt(row);
        populate(0);
    });
    connect(apply, &QPushButton::clicked, &dialog, [&] {
        int const row = selected();
        if (row < 0 || row >= m_cameraPosePresets.size() || !editBlock(m_cameraPosePresets[row]).isEmpty()) {
            refresh();
            return;
        }
        BoardCameraPose const pose = m_cameraPosePresets[row].pose;
        if (m_document.setCameraKey(address.first, address.second, local, pose))
            dialog.accept();
    });

    populate(0);
    dialog.resize(458, 350);
    choice->setFocus(Qt::OtherFocusReason);
    dialog.exec();
}