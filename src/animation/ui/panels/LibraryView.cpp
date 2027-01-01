#include "actions/theme/Theme.h"
#include "animation/ui/panels/LibraryView.h"
#include <QApplication>
#include "actions/theme/AppSettings.h"
#include "actions/theme/InterfaceColours.h"
#include <algorithm>

#include <functional>

#include <cmath>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDrag>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QInputDialog>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSplitter>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

#include "canvas/Canvas.h"
#include "render/images/ImageFiles.h"
#include "model/media/MediaFormats.h"

QString const LibraryView::kSuffix = QStringLiteral("ecltpl");
QString const LibraryView::kMimeType = QStringLiteral("application/x-eclipse-template");
QString const LibraryView::kSymbolMimeType = QStringLiteral("application/x-eclipse-symbol");
QString const LibraryView::kSymbolsFolder = QStringLiteral("eclipse:symbols");

namespace {
// The list of templates: one dragged out of it carries the path of its file.
class TemplateList : public QListWidget {
public:
    using QListWidget::QListWidget;

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QListWidget::paintEvent(event);
        if (count() > 0)
            return;
        QPainter painter(viewport());
        painter.setPen(palette().color(QPalette::Disabled, QPalette::Text));
        painter.drawText(viewport()->rect().adjusted(16, 16, -16, -16), Qt::AlignCenter | Qt::TextWordWrap,
                         LibraryView::tr("Nothing here yet. Select layers, then New Template from Selection keeps them for other scenes."));
    }
    void startDrag(Qt::DropActions) override
    {
        QListWidgetItem* const item = currentItem();
        if (!item)
            return;
        QMimeData* const mime = new QMimeData;
        QString const path = item->data(Qt::UserRole).toString();
        if (int const symbol = LibraryView::symbolIdOf(path))
            mime->setData(LibraryView::kSymbolMimeType, QByteArray::number(symbol));
        else
            mime->setData(LibraryView::kMimeType, path.toUtf8());
        QDrag* const drag = new QDrag(this);
        drag->setMimeData(mime);
        drag->setPixmap(item->icon().pixmap(iconSize()));
        drag->exec(Qt::CopyAction);
    }
};
}  // namespace

QString LibraryView::defaultFolder()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(QStringLiteral("Eclipse Library"));
}

int LibraryView::firstDrawnFrame(Scene const& scene)
{
    for (int f = 0; f < scene.frameCount(); ++f)
        for (Layer const& layer : scene.layers)
            if (layer.holdsDrawings() && layer.drawingAt(f) != Layer::kNoDrawing)
                return f;
    return 0;
}

bool LibraryView::isTemplate(QString const& path)
{
    return QFileInfo(path).suffix().compare(kSuffix, Qt::CaseInsensitive) == 0;
}

// The picture of a thing that is not a template: a sound as a run of bars, a palette as its colours.
static QImage otherPicture(QString const& path, QSize size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(InterfaceColours::get("libraryThumbnailBackground"));
    if (size.isEmpty())
        return image;
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    if(auto const* format=ImageFiles::find(QFileInfo(path).suffix());format && format->readable) {
        QImage const picture=ImageFiles::load(path).scaled(size,Qt::KeepAspectRatio,Qt::SmoothTransformation);
        painter.drawImage(QPoint((size.width()-picture.width())/2,(size.height()-picture.height())/2),picture);
        return image;
    }
    if (QFileInfo(path).suffix().compare(QLatin1String("eclpal"), Qt::CaseInsensitive) == 0) {
        QFile file(path);
        QJsonArray const colours = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object()[QStringLiteral("colours")].toArray() : QJsonArray();
        int const across = 4, down = 3;
        double const w = size.width() / double(across), h = size.height() / double(down);
        for (int i = 0; i < std::min<int>(int(colours.size()), across * down); ++i) {
            QColor const colour(colours[i].toObject()[QStringLiteral("color")].toString());
            painter.fillRect(QRectF((i % across) * w + 1.0, (i / across) * h + 1.0, w - 2.0, h - 2.0), colour.isValid() ? colour : QColor(Qt::gray));
        }
    } else {
        // (Bars as of a sound - the same for every sound: it is not read to make them.)
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(110, 190, 230));
        int const bars = 14;
        double const step = size.width() / double(bars + 1);
        for (int i = 0; i < bars; ++i) {
            double const tall = size.height() * (0.2 + 0.6 * std::abs(std::sin(i * 1.7 + 0.6)));
            painter.drawRoundedRect(QRectF(step * (i + 0.6), (size.height() - tall) / 2.0, step * 0.6, tall), 1.5, 1.5);
        }
    }
    return image;
}

QImage LibraryView::picture(Scene const& scene, int frame, QSize size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(InterfaceColours::get("libraryThumbnailBackground"));
    if (scene.width < 1 || scene.height < 1 || size.isEmpty())
        return image;
    // The frame of the scene, as large as fits, in the middle.
    double const scale = std::min(double(size.width()) / scene.width, double(size.height()) / scene.height);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate((size.width() - scene.width * scale) / 2.0, (size.height() - scene.height * scale) / 2.0);
    painter.scale(scale, scale);
    painter.setClipRect(QRectF(0, 0, scene.width, scene.height));
    Canvas::paintFrame(painter, scene, std::clamp(frame, 0, scene.frameCount() - 1));
    return image;
}

LibraryView::LibraryView(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("LibraryView"));

    // The template chosen, larger, with its frames to look through.
    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("LibraryPreview"));
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumHeight(120);
    m_preview->setStyleSheet(QStringLiteral("background-color: %1;").arg(InterfaceColours::get("libraryThumbnailBackground").name()));
    m_scrub = new QSlider(Qt::Horizontal, this);
    m_scrub->setObjectName(QStringLiteral("LibraryScrub"));
    m_scrub->setEnabled(false);
    m_about = new QLabel(this);
    m_about->setObjectName(QStringLiteral("LibraryAbout"));

    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("LibrarySearch"));
    m_search->setPlaceholderText(tr("Search"));
    m_search->setClearButtonEnabled(true);

    m_folderList = new QListWidget(this);
    m_folderList->setObjectName(QStringLiteral("LibraryFolders"));
    TemplateList* const items = new TemplateList(this);
    m_items = items;
    m_items->setObjectName(QStringLiteral("LibraryItems"));
    m_items->setViewMode(QListView::IconMode);
    m_items->setResizeMode(QListView::Adjust);
    m_items->setMovement(QListView::Static);
    m_items->setIconSize(QSize(96, 54));
    m_items->setGridSize(QSize(112, 82));
    m_items->setWordWrap(true);
    m_items->setDragEnabled(true);
    m_items->setToolTip(tr("Double-click a template to put it in the scene, or drag it onto the Timeline or the Camera view."));

    auto small = [this](QString const& text, QString const& tip, char const* name, char const* face) {
        QToolButton* const b = new QToolButton(this);
        b->setText(text);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        b->setObjectName(QLatin1String(name));
        Theme::face(*b, face);
        return b;
    };
    QToolButton* const addFolderButton = small(QStringLiteral("+"), tr("Add a folder to the library"), "LibraryAddFolder", "misc/add");
    QToolButton* const newFolderButton = small(QString(QChar(0x2295)), tr("Make a new folder inside the selected one"), "LibraryNewFolder", "misc/newfolder");
    QToolButton* const removeFolderButton = small(QString(QChar(0x2212)), tr("Take the selected folder out of the library (its files stay)"), "LibraryRemoveFolder", "misc/remove");
    QPushButton* const create = new QPushButton(tr("New Template from Selection..."), this);
    create->setObjectName(QStringLiteral("LibraryCreate"));
    QPushButton* const insert = new QPushButton(tr("Insert"), this);
    insert->setObjectName(QStringLiteral("LibraryInsert"));
    QPushButton* const asSymbol = new QPushButton(tr("As Symbol"), this);
    asSymbol->setObjectName(QStringLiteral("LibraryInsertSymbol"));
    asSymbol->setToolTip(tr("Puts the template in as a symbol: its layers kept together, shown by one layer."));
    QPushButton* const special = new QPushButton(tr("Paste Special..."), this);
    special->setObjectName(QStringLiteral("LibraryPasteSpecial"));
    special->setToolTip(tr("Puts the template in as new layers or onto the layers of the same names, with or without its drawings and keyframes."));
    QPushButton* const rename = new QPushButton(tr("Rename..."), this);
    rename->setObjectName(QStringLiteral("LibraryRename"));
    QPushButton* const remove = new QPushButton(tr("Delete"), this);
    remove->setObjectName(QStringLiteral("LibraryDelete"));

    QWidget* const left = new QWidget(this);
    QVBoxLayout* const leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(2);
    QHBoxLayout* const folderBar = new QHBoxLayout;
    folderBar->addWidget(new QLabel(tr("Folders"), left));
    folderBar->addStretch(1);
    folderBar->addWidget(addFolderButton);
    folderBar->addWidget(newFolderButton);
    folderBar->addWidget(removeFolderButton);
    QToolButton* const viewButton = small(QStringLiteral("\u2630"), tr("How the templates are shown"), "LibraryViewMode", "misc/viewlist");
    viewButton->setPopupMode(QToolButton::InstantPopup);
    QMenu* const viewMenu = new QMenu(viewButton);
    connect(viewMenu->addAction(tr("View Icons with Names")), &QAction::triggered, this, [this] { setItemsView(0); });
    connect(viewMenu->addAction(tr("View as Icons")), &QAction::triggered, this, [this] { setItemsView(1); });
    connect(viewMenu->addAction(tr("View as List")), &QAction::triggered, this, [this] { setItemsView(2); });
    viewButton->setMenu(viewMenu);
    folderBar->addWidget(viewButton);
    leftLayout->addLayout(folderBar);
    leftLayout->addWidget(m_folderList, 1);
    QSplitter* const lists = new QSplitter(Qt::Horizontal, this);
    lists->addWidget(left);
    lists->addWidget(m_items);
    lists->setStretchFactor(0, 0);
    lists->setStretchFactor(1, 1);
    lists->setSizes({130, 300});

    QHBoxLayout* const buttons = new QHBoxLayout;
    buttons->addWidget(create);
    buttons->addStretch(1);
    buttons->addWidget(insert);
    buttons->addWidget(asSymbol);
    buttons->addWidget(special);
    buttons->addWidget(rename);
    buttons->addWidget(remove);
    QVBoxLayout* const layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(3);
    layout->addWidget(m_preview);
    layout->addWidget(m_scrub);
    layout->addWidget(m_about);
    layout->addWidget(m_search);
    layout->addWidget(lists, 1);
    layout->addLayout(buttons);

    connect(m_folderList, &QListWidget::currentRowChanged, this, [this] {
        if (!showingSymbols() && m_folderList->currentItem())
            m_lastFileFolder = m_folderList->currentItem()->data(Qt::UserRole).toString();
        refresh();
    });
    connect(m_items, &QListWidget::currentItemChanged, this, [this] { showTemplate(); });
    // Version Swapper Mode: a template clicked is swapped onto the scene.
    connect(m_items, &QListWidget::itemClicked, this, [this](QListWidgetItem*) {
        if (m_versionSwapper && isTemplate(currentTemplate()))
            emit versionSwapRequested(currentTemplate());
    });
    connect(m_items, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        QString const path = item->data(Qt::UserRole).toString();
        if (int const symbol = symbolIdOf(path))
            emit insertSymbolRequested(symbol);
        else
            emit insertRequested(path);
    });
    connect(m_search, &QLineEdit::textChanged, this, [this] { refresh(); });
    connect(m_scrub, &QSlider::valueChanged, this, &LibraryView::showFrame);
    connect(create, &QPushButton::clicked, this, &LibraryView::createRequested);
    connect(insert, &QPushButton::clicked, this, [this] {
        if (int const symbol = symbolIdOf(currentTemplate()))
            emit insertSymbolRequested(symbol);
        else if (!currentTemplate().isEmpty())
            emit insertRequested(currentTemplate());
    });
    connect(asSymbol, &QPushButton::clicked, this, [this] {
        if (int const symbol = symbolIdOf(currentTemplate()))
            emit insertSymbolRequested(symbol);
        else if (currentTemplate().endsWith(QLatin1Char('.') + kSuffix))
            emit insertAsSymbolRequested(currentTemplate());
    });
    connect(special, &QPushButton::clicked, this, [this] {
        if (currentTemplate().endsWith(QLatin1Char('.') + kSuffix))
            emit pasteSpecialRequested(currentTemplate());
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        if (int const symbol = symbolIdOf(currentTemplate()))
            emit deleteSymbolRequested(symbol);
        else
            deleteCurrent(true);
    });
    connect(rename, &QPushButton::clicked, this, [this] {
        QString const path = currentTemplate();
        if (path.isEmpty())
            return;
        if (int const symbol = symbolIdOf(path)) {
            bool ok = false;
            QString const name = QInputDialog::getText(this, tr("Rename Symbol"), tr("Enter Symbol's Name"), QLineEdit::Normal,
                                                       m_items->currentItem()->data(Qt::UserRole + 9).toString(), &ok);
            if (ok && !name.trimmed().isEmpty())
                emit renameSymbolRequested(symbol, name.trimmed());
            return;
        }
        bool ok = false;
        QString const name = QInputDialog::getText(this, tr("Rename Template"), tr("Name of the template:"), QLineEdit::Normal,
                                                   QFileInfo(path).completeBaseName(), &ok);
        if (ok && name.trimmed() != QFileInfo(path).completeBaseName() && !renameCurrent(name))
            QMessageBox::warning(this, tr("Eclipse"), tr("The template could not be given that name: it is taken, or it is not a name a file can have."));
    });
    connect(addFolderButton, &QToolButton::clicked, this, [this] {
        QString const folder = QFileDialog::getExistingDirectory(this, tr("Add a Folder to the Library"), currentFolder());
        QString why;
        if (folder.isEmpty())
            return;
        if (addFolder(folder, &why))
            setCurrentFolder(int(m_folders.size()) - 1);
        else
            QMessageBox::information(this, tr("Open Library"), why);
    });
    connect(removeFolderButton, &QToolButton::clicked, this, [this] {
        // Only a folder of the library itself is taken out of it; one inside it is part of that folder.
        if (m_folderList->currentItem())
            removeFolder(m_folderList->currentItem()->data(Qt::UserRole + 1).toInt());
    });
    // The right button on a folder: the same, and Refresh for what was changed outside the program.
    m_folderList->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_folderList, &QListWidget::customContextMenuRequested, this, [this](QPoint const& pos) {
        if (QListWidgetItem* const item = m_folderList->itemAt(pos))
            m_folderList->setCurrentItem(item);
        showManagementMenu(true,pos);
    });
    connect(newFolderButton, &QToolButton::clicked, this, [this] {
        bool ok = false;
        QString const name = QInputDialog::getText(this, tr("New Folder"), tr("Name of the folder to make in \"%1\":").arg(QDir(currentFolder()).dirName()),
                                                   QLineEdit::Normal, tr("New Folder"), &ok);
        if (ok && !addSubFolder(name))
            QMessageBox::warning(this, tr("Eclipse"), tr("The folder could not be made: the name is taken, or it is not a name a folder can have."));
    });

    // The folders kept from last time, after the one that is always there.
    QStringList kept = QSettings(QStringLiteral("Eclipse"), QStringLiteral("Eclipse")).value(QStringLiteral("library/folders")).toStringList();
    kept.removeAll(defaultFolder());
    kept.prepend(defaultFolder());
    setupManagement();
    setFolders(kept);
}

void LibraryView::remember()
{
    QSettings(QStringLiteral("Eclipse"), QStringLiteral("Eclipse")).setValue(QStringLiteral("library/folders"), m_folders.mid(1));
}

void LibraryView::showFolders()
{
    QString const was = m_folderList->currentItem() ? m_folderList->currentItem()->data(Qt::UserRole).toString() : QString();
    {
        QSignalBlocker const block(m_folderList);
        m_folderList->clear();
        // Each folder of the library, and under it - set in - the folders inside it.
        std::function<void(QString const&, int, int)> list = [&](QString const& folder, int root, int depth) {
            QListWidgetItem* const item = new QListWidgetItem(QString(depth * 4, QChar(0x20)) + QDir(folder).dirName(), m_folderList);
            item->setToolTip(QDir::toNativeSeparators(folder));
            item->setData(Qt::UserRole, folder);
            item->setData(Qt::UserRole + 1, depth == 0 ? root : -1);
            if (depth >= 6)
                return;     // deep enough for a library
            for (auto const& inner : QDir(folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name | QDir::IgnoreCase))
                if(!inner.isJunction() && !isPackFolder(inner.absoluteFilePath())) list(inner.absoluteFilePath(), root, depth + 1);
        };
        if (m_document) {
            QListWidgetItem* const symbols = new QListWidgetItem(tr("Scene Symbols"), m_folderList);
            symbols->setToolTip(tr("The symbols of the scene: drag one into the Timeline, or Insert it, to show it on a layer."));
            symbols->setData(Qt::UserRole, kSymbolsFolder);
            symbols->setData(Qt::UserRole + 1, -2);
        }
        for (int i = 0; i < m_folders.size(); ++i)
            list(m_folders[i], i, 0);
        int row = m_document ? 1 : 0;
        for (int i = 0; i < m_folderList->count(); ++i)
            if (m_folderList->item(i)->data(Qt::UserRole).toString() == was)
                row = i;
        m_folderList->setCurrentRow(row);
    }
    refresh();
}

void LibraryView::setFolders(QStringList const& folders)
{
    m_locks.clear(); m_readOnly.clear();
    m_folders.clear();
    for(auto const& folder : folders) {
        if(folder.trimmed().isEmpty()) continue;
        QFileInfo const info(QDir(folder).absolutePath());
        if(info.isRoot() || info.isSymLink() || info.isJunction() || (info.exists() && !info.isDir())) continue;
        QString const absolute=info.absoluteFilePath(); bool overlap=false;
        for(auto const& existing : m_folders) overlap=overlap || absolute.compare(existing,Qt::CaseInsensitive)==0 || absolute.startsWith(existing+QLatin1Char('/'),Qt::CaseInsensitive) || existing.startsWith(absolute+QLatin1Char('/'),Qt::CaseInsensitive);
        if(!overlap) m_folders<<absolute;
    }
    if (m_folders.isEmpty())
        m_folders << defaultFolder();
    showFolders();
}

bool LibraryView::addFolder(QString const& folder, QString* why)
{
    QString const clean = QDir(folder).absolutePath();
    QFileInfo const info(clean);
    auto refuse = [&](QString const& reason) {
        if (why)
            *why = reason;
        return false;
    };
    if (folder.trimmed().isEmpty() || !info.isDir() || info.isRoot() || info.isSymLink() || info.isJunction())
        return refuse(tr("That folder cannot be a library."));
    if (m_folders.contains(clean, Qt::CaseInsensitive))
        return refuse(tr("This folder is already open as %1.").arg(QDir::toNativeSeparators(clean)));
    for (auto const& existing : m_folders)
        if (clean.startsWith(existing + QLatin1Char('/'), Qt::CaseInsensitive) || existing.startsWith(clean + QLatin1Char('/'), Qt::CaseInsensitive))
            return refuse(tr("This folder is already open as part of %1.").arg(QDir::toNativeSeparators(existing)));
    // Opening Library: its folders read (a large one takes a moment).
    QString const before = m_about->text();
    m_about->setText(tr("Opening Library..."));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    m_folders << clean;
    remember();
    showFolders();
    QApplication::restoreOverrideCursor();
    m_about->setText(before);
    return true;
}

void LibraryView::removeFolder(int index)
{
    if (index < 1 || index >= m_folders.size())
        return;     // the first folder is the library itself
    m_locks.remove(m_folders[index]); m_readOnly.remove(m_folders[index]); m_folders.removeAt(index);
    remember();
    showFolders();
}

QString LibraryView::currentFolder() const
{
    QString const shown = m_folderList->currentItem() ? m_folderList->currentItem()->data(Qt::UserRole).toString() : QString();
    if (shown.isEmpty() || shown == kSymbolsFolder)
        return m_lastFileFolder.isEmpty() || rootFor(m_lastFileFolder).isEmpty() ? m_folders.value(0) : m_lastFileFolder;
    return shown;
}

void LibraryView::setCurrentFolder(int index)
{
    for (int row = 0; row < m_folderList->count(); ++row)
        if (m_folderList->item(row)->data(Qt::UserRole + 1).toInt() == index)
            m_folderList->setCurrentRow(row);
}

bool LibraryView::setCurrentPath(QString const& folder)
{
    for (int row = 0; row < m_folderList->count(); ++row) {
        if (QDir(m_folderList->item(row)->data(Qt::UserRole).toString()) == QDir(folder)) {
            m_folderList->setCurrentRow(row);
            return true;
        }
    }
    return false;
}

QStringList LibraryView::shownFolders() const
{
    QStringList shown;
    for (int row = 0; row < m_folderList->count(); ++row)
        if (m_folderList->item(row)->data(Qt::UserRole).toString() != kSymbolsFolder)
            shown << m_folderList->item(row)->data(Qt::UserRole).toString();
    return shown;
}

bool LibraryView::addSubFolder(QString const& name)
{
    QString const clean = name.trimmed();
    QDir const here(currentFolder());
    if (showingSymbols() || !validEntryName(clean) || !canModifyPath(here.filePath(clean)) || here.exists(clean) || !here.mkdir(clean))
        return false;
    showFolders();
    setCurrentPath(here.filePath(clean));
    return true;
}

void LibraryView::setSearch(QString const& text)
{
    m_search->setText(text);
}

void LibraryView::refresh()
{
    if (showingSymbols()) {
        fillSymbols();
        return;
    }
    QString const chosen = currentTemplate();
    QString const wanted = m_search->text().trimmed();
    QSet<QString> activeThumbnails;
    {
        QSignalBlocker const block(m_items);
        m_items->clear();
        QDir const dir(currentFolder());
        QStringList patterns{QStringLiteral("*.")+kSuffix,QStringLiteral("*.wav"),QStringLiteral("*.eclpal"),QStringLiteral("*.jpeg")};
        for(auto const& format : ImageFiles::formats()) if(format.readable) {
            patterns << QStringLiteral("*.")+format.suffix;
            for(QString const& alias : format.aliases) patterns << QStringLiteral("*.")+alias;
        }
        for(auto const& format : MediaFormats::audioFormats()) {
            if(!format.suffix.isEmpty()) patterns << QStringLiteral("*.")+format.suffix;
            for(QString const& alias : format.aliases) patterns << QStringLiteral("*.")+alias;
        }
        for(auto const& format : MediaFormats::videoFormats()) {
            if(format.writable) patterns << QStringLiteral("*.")+format.suffix;
            for(QString const& alias : format.aliases) patterns << QStringLiteral("*.")+alias;
        }
        for (QFileInfo const& file : dir.entryInfoList(patterns, QDir::Files,
                                                       QDir::Name | QDir::IgnoreCase)) {
            if (!wanted.isEmpty() && !file.completeBaseName().contains(wanted, Qt::CaseInsensitive))
                continue;
            if (!isTemplate(file.absoluteFilePath())) {
                // A sound or a palette: told apart by its picture, and named with what it is.
                QListWidgetItem* const item = new QListWidgetItem(QIcon(QPixmap::fromImage(otherPicture(file.absoluteFilePath(), m_items->iconSize()))),
                                                                  file.fileName(), m_items);
                item->setData(Qt::UserRole, file.absoluteFilePath());
                item->setToolTip(QDir::toNativeSeparators(file.absoluteFilePath()));
                if (file.absoluteFilePath() == chosen)
                    m_items->setCurrentItem(item);
                continue;
            }
            // Its picture is made once for each version of the file.
            QString const key = file.absoluteFilePath() + QLatin1Char('|') + QString::number(file.lastModified().toMSecsSinceEpoch()) + QLatin1Char('|') + QString::number(file.size()) + QLatin1Char('|') + QString::number(InterfaceColours::get("libraryThumbnailBackground").rgba());
            activeThumbnails.insert(key);
            auto thumbnail = m_thumbnails.find(key);
            bool const generate=!m_suppressThumbnails && (m_forceThumbnails || settings().value(QStringLiteral("prefs/libraryAutoThumbnails"),true).toBool());
            if (thumbnail == m_thumbnails.end() && generate) {
                Scene scene;
                QString error;
                QSize const size(96*m_thumbnailPercent/100,54*m_thumbnailPercent/100);
                QImage image(size, QImage::Format_ARGB32_Premultiplied);
                image.fill(QColor(70, 40, 40));     // a file that cannot be read
                if (Scene::load(file.absoluteFilePath(), scene, &error))
                    image = picture(scene, firstDrawnFrame(scene), size);
                thumbnail = m_thumbnails.insert(key, image);
            }
            QListWidgetItem* const item = new QListWidgetItem(thumbnail==m_thumbnails.end()?QIcon():QIcon(QPixmap::fromImage(thumbnail.value())), file.completeBaseName(), m_items);
            item->setData(Qt::UserRole, file.absoluteFilePath());
            item->setToolTip(QDir::toNativeSeparators(file.absoluteFilePath()));
            if (file.absoluteFilePath() == chosen)
                m_items->setCurrentItem(item);
        }
    }
    for(auto it=m_thumbnails.begin();it!=m_thumbnails.end();) { if(!activeThumbnails.contains(it.key())) it=m_thumbnails.erase(it); else ++it; }
    setItemsView(settings().value(QStringLiteral("library/itemsView"), 0).toInt());
    showTemplate();
}

void LibraryView::setItemsView(int mode)
{
    mode = std::clamp(mode, 0, 3);
    settings().setValue(QStringLiteral("library/itemsView"), mode);
    // (As big as Preferences say thumbnails are; half that in a list.)
    QSize const full(96 * m_thumbnailPercent / 100, 54 * m_thumbnailPercent / 100);
    m_items->setViewMode(mode >= 2 ? QListView::ListMode : QListView::IconMode);
    m_items->setIconSize(mode >= 2 ? full / 2 : full);
    m_items->setGridSize(mode >= 2 ? QSize() : mode == 1 ? full + QSize(8, 8) : full + QSize(16, 28));
    for (int i = 0; i < m_items->count(); ++i) {
        QListWidgetItem* const item = m_items->item(i);
        if (!item->data(Qt::UserRole + 9).isValid())
            item->setData(Qt::UserRole + 9, item->text());
        item->setText(mode == 1 ? QString() : item->data(Qt::UserRole + 9).toString());
        if(mode==3) { QFileInfo const info(item->data(Qt::UserRole).toString()); item->setText(item->text()+tr("\n%1 bytes — %2 — %3").arg(info.size()).arg(info.suffix().toUpper(),info.lastModified().toString(Qt::ISODate))); }
    }
}

QStringList LibraryView::templates() const
{
    QStringList paths;
    for (int i = 0; i < m_items->count(); ++i)
        if (isTemplate(m_items->item(i)->data(Qt::UserRole).toString()))
            paths << m_items->item(i)->data(Qt::UserRole).toString();
    return paths;
}

QStringList LibraryView::otherItems() const
{
    QStringList paths;
    for (int i = 0; i < m_items->count(); ++i)
        if (!isTemplate(m_items->item(i)->data(Qt::UserRole).toString()))
            paths << m_items->item(i)->data(Qt::UserRole).toString();
    return paths;
}

QString LibraryView::currentTemplate() const
{
    QListWidgetItem const* const item = m_items->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

void LibraryView::setCurrentTemplate(QString const& path)
{
    for (int i = 0; i < m_items->count(); ++i)
        if (QFileInfo(m_items->item(i)->data(Qt::UserRole).toString()) == QFileInfo(path))
            m_items->setCurrentRow(i);
}

void LibraryView::showTemplate()
{
    QString const path = currentTemplate();
    QString error;
    m_shownPath.clear();
    if (showSymbol(path))
        return;
    if (!path.isEmpty() && !isTemplate(path)) {
        // A sound or a palette: its picture, and what it is.
        m_shown = Scene();
        m_preview->setPixmap(QPixmap::fromImage(otherPicture(path, QSize(std::max(160, m_preview->width()), std::max(120, m_preview->height())))));
        bool const palette = QFileInfo(path).suffix().compare(QLatin1String("eclpal"), Qt::CaseInsensitive) == 0;
        if(auto const* format=ImageFiles::find(QFileInfo(path).suffix());format && format->readable) {
            m_about->setText(tr("%1   -   an image: Insert adds it as a drawing layer").arg(QFileInfo(path).completeBaseName()));
            m_scrub->setEnabled(false);
            return;
        }
        if(MediaFormats::video(QFileInfo(path).suffix())) {
            m_about->setText(tr("%1   -   a movie: Insert adds its pictures and sound").arg(QFileInfo(path).completeBaseName()));
            m_scrub->setEnabled(false);
            return;
        }
        m_about->setText(palette ? tr("%1   -   a palette: Insert adds it to the scene's palettes").arg(QFileInfo(path).completeBaseName())
                                 : tr("%1   -   a sound: Insert puts it on a sound layer from the current frame").arg(QFileInfo(path).completeBaseName()));
        m_scrub->setEnabled(false);
        return;
    }
    if (path.isEmpty() || !Scene::load(path, m_shown, &error)) {
        m_shown = Scene();
        m_preview->setPixmap(QPixmap());
        m_preview->setText(path.isEmpty() ? tr("No template selected") : tr("Cannot read this template:\n%1").arg(error));
        m_about->setText(QString());
        m_scrub->setEnabled(false);
        return;
    }
    m_shownPath = path;
    {
        QSignalBlocker const block(m_scrub);
        m_scrub->setRange(0, m_shown.frameCount() - 1);
        m_scrub->setValue(firstDrawnFrame(m_shown));
    }
    m_scrub->setEnabled(m_shown.frameCount() > 1);
    m_about->setText(tr("%1   -   %n layer(s)", nullptr, int(m_shown.layers.size())).arg(QFileInfo(path).completeBaseName())
                     + tr(", %n frame(s)", nullptr, m_shown.frameCount()));
    showFrame(m_scrub->value());
}

void LibraryView::showFrame(int frame)
{
    if (m_shownPath.isEmpty())
        return;
    QSize const size(std::max(160, m_preview->width()), std::max(120, m_preview->height()));
    m_preview->setPixmap(QPixmap::fromImage(picture(m_shown, frame, size)));
}

bool LibraryView::renameCurrent(QString const& name)
{
    QString const path = currentTemplate();
    QString const clean = name.trimmed();
    if (path.isEmpty() || !validEntryName(clean) || !canModifyPath(path))
        return false;
    QFileInfo const info(path);
    QString const to = info.absolutePath() + QLatin1Char('/') + clean + QLatin1Char('.') + info.suffix();
    if (QFileInfo::exists(to) || QFileInfo::exists(Scene::templateFilesFolder(to)) || !QFile::rename(path, to))
        return false;
    carryPackFolder(path, to, true);
    refresh();
    setCurrentTemplate(to);
    return true;
}

bool LibraryView::deleteCurrent(bool ask)
{
    QString const path = currentTemplate();
    if (path.isEmpty() || !canModifyPath(path))
        return false;
    if (ask && QMessageBox::question(this, tr("Eclipse"), tr("Delete the template \"%1\"?\nIts file is removed from the library folder.").arg(QFileInfo(path).completeBaseName()))
                   != QMessageBox::Yes)
        return false;
    bool const gone = QFile::remove(path);
    // (The files packed with it go to the Recycle Bin.)
    if (gone && QFileInfo(Scene::templateFilesFolder(path)).isDir())
        QFile::moveToTrash(Scene::templateFilesFolder(path));
    refresh();
    return gone;
}

void LibraryView::setThumbnailScale(int percent)
{
    percent = std::clamp(percent, 50, 200);
    if (percent == m_thumbnailPercent)
        return;
    m_thumbnailPercent = percent;
    m_thumbnails.clear();
    refresh();
}

QSize LibraryView::thumbnailSize() const
{
    return m_items->iconSize();
}
