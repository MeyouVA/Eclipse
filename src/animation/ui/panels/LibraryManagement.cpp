#include <QFileDialog>
#include "animation/ui/panels/LibraryView.h"
#include "actions/theme/AppSettings.h"
#include "actions/manager/ActionManager.h"
#include <QAction>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

void LibraryView::setupManagement()
{
    auto* button=new QToolButton(this); button->setObjectName(QStringLiteral("LibraryMenu")); button->setText(tr("Library")); button->setToolButtonStyle(Qt::ToolButtonTextOnly); button->setPopupMode(QToolButton::InstantPopup);
    auto* menu=new QMenu(button); button->setMenu(menu); qobject_cast<QVBoxLayout*>(layout())->insertWidget(0,button,0,Qt::AlignLeft);
    auto* folders=menu->addMenu(tr("Folders")); folders->setObjectName(QStringLiteral("LibraryFolderMenu"));
    auto* items=menu->addMenu(tr("Items")); items->setObjectName(QStringLiteral("LibraryItemMenu"));
    auto* view=menu->addMenu(tr("View"));
    auto add=[this](QMenu* parent,QString const& text,char const* name,auto callback) { auto* action=parent->addAction(text); action->setObjectName(QLatin1String(name)); connect(action,&QAction::triggered,this,callback); return action; };
    auto* rights=add(folders,tr("Right To Modify"),"LibraryModify",[this](bool checked) { QString error; if(!setRightToModify(checked,&error)) QMessageBox::warning(this,tr("Library"),error); }); rights->setCheckable(true); items->addAction(rights);
    auto update=[this,rights] { rights->setChecked(rightToModify()); }; connect(folders,&QMenu::aboutToShow,this,update); connect(items,&QMenu::aboutToShow,this,update);
    add(folders,tr("Open Library..."),"LibraryOpen",[this] { findChild<QToolButton*>(QStringLiteral("LibraryAddFolder"))->click(); });
    add(folders,tr("Close Library"),"LibraryClose",[this] { removeFolder(int(m_folders.indexOf(rootFor(currentFolder())))); });
    add(folders,tr("New Folder..."),"LibraryMakeFolder",[this] { findChild<QToolButton*>(QStringLiteral("LibraryNewFolder"))->click(); });
    add(folders,tr("Rename Folder..."),"LibraryRenameFolder",[this] { bool okay=false; QString const name=QInputDialog::getText(this,tr("Rename Folder"),tr("Folder name:"),QLineEdit::Normal,QFileInfo(currentFolder()).fileName(),&okay); if(okay && !renameFolder(name)) QMessageBox::warning(this,tr("Library"),tr("The folder could not be renamed. Check its name, write rights and library roots.")); });
    add(folders,tr("Delete Folder..."),"LibraryDeleteFolder",[this] { deleteFolder(true); });
    auto* refresh=add(folders,tr("Refresh"),"LibraryRefresh",[this] { refreshFolders(); }); items->addAction(refresh);
    auto* open=add(folders,tr("Open As Folder"),"LibraryOpenFolder",[this] { QDesktopServices::openUrl(QUrl::fromLocalFile(currentFolder())); }); items->addAction(open);
    auto* importItem=add(items,tr("Import Files..."),"LibraryImportFiles",[this] {
        QStringList const files=QFileDialog::getOpenFileNames(this,tr("Import Files"),QString(),tr("All import files (*)"));
        if(files.isEmpty()) return;
        QString error;
        importFiles(files,&error);
        if(!error.isEmpty()) QMessageBox::warning(this,tr("Library"),error);
    });
    folders->addAction(importItem);
    auto* newSymbol=add(items,tr("New Symbol"),"LibraryNewSymbol",[this] { emit newSymbolRequested(); });
    auto* copySymbol=add(items,tr("Duplicate Symbol"),"LibraryDuplicateSymbol",[this] { if(int const id=symbolIdOf(currentTemplate())) emit copySymbolRequested(id); });
    connect(items,&QMenu::aboutToShow,this,[this,newSymbol,copySymbol] { newSymbol->setVisible(m_document!=nullptr); copySymbol->setVisible(symbolIdOf(currentTemplate())!=0); });
    auto* cut=add(items,tr("Cut"),"LibraryCut",[this] { copyCurrent(true); });
    auto* copy=add(items,tr("Copy"),"LibraryCopy",[this] { copyCurrent(false); });
    auto paste=[this] {
        QString error;
        auto ask=[this](QString const& taken) { bool ok=false; QString const name=QInputDialog::getText(this,tr("Paste"),tr("\"%1\" is taken here. Enter a new file name for the template.").arg(taken),QLineEdit::Normal,taken+tr(" copy"),&ok); return ok?name:QString(); };
        if(!pasteHere(&error,ask) && !error.isEmpty()) QMessageBox::warning(this,tr("Library"),error);
    };
    auto* pasteItem=add(items,tr("Paste"),"LibraryPaste",paste); folders->addAction(pasteItem);
    auto* optimize=add(items,tr("Optimize Template"),"LibraryOptimize",[this] { QString report; if(optimizeCurrent(true,&report)) QMessageBox::information(this,tr("Optimize Template"),report); else if(!report.isEmpty()) QMessageBox::warning(this,tr("Optimize Template"),report); });
    auto* preview=add(items,tr("Preview Template"),"LibraryPreviewTemplate",[this] { previewCurrent(); });
    auto* review=add(items,tr("Review Template Insertion..."),"LibraryReviewTemplateInsertion",
                     [this] { if(m_document && isTemplate(currentTemplate())) emit reviewTemplateInsertionRequested(); });
    connect(items,&QMenu::aboutToShow,this,[this,review] { review->setVisible(m_document && isTemplate(currentTemplate())); });
    auto* edit=add(items,tr("Edit Template"),"LibraryEditTemplate",[this] { if(isTemplate(currentTemplate())) emit editTemplateRequested(currentTemplate()); });
    auto* scale=add(items,tr("Set Scale Factor..."),"LibrarySetScaleFactor",[this] { if(isTemplate(currentTemplate())) emit scaleFactorRequested(currentTemplate()); });
    auto* replace=add(items,tr("Replace Drawing"),"LibraryReplaceDrawing",[this] { if(isPictureFile(currentTemplate())) emit replaceDrawingRequested(currentTemplate()); });
    connect(items,&QMenu::aboutToShow,this,[this,replace] { replace->setVisible(isPictureFile(currentTemplate())); });
    auto* swapper=add(folders,tr("Version Swapper Mode"),"LibraryVersionSwapper",[this](bool checked) { setVersionSwapper(checked); }); swapper->setCheckable(true); items->addAction(swapper);
    connect(items,&QMenu::aboutToShow,this,[this,cut,copy,pasteItem,optimize,preview,edit,scale] {
        bool const file=!currentTemplate().isEmpty() && !symbolIdOf(currentTemplate());
        cut->setEnabled(file); copy->setEnabled(file); pasteItem->setEnabled(hasClipboard() && !showingSymbols());
        optimize->setEnabled(isTemplate(currentTemplate())); preview->setEnabled(isTemplate(currentTemplate()) || symbolIdOf(currentTemplate()));
        edit->setEnabled(isTemplate(currentTemplate()));
        // (Only a template with a 3D model in it has a scale factor to set.)
        scale->setVisible(isTemplate(currentTemplate()) && m_shownPath==currentTemplate() && m_shown.hasModels());
    });
    connect(folders,&QMenu::aboutToShow,this,[this,pasteItem] { pasteItem->setEnabled(hasClipboard() && !showingSymbols()); });
    add(items,tr("Rename..."),"LibraryRenameItem",[this] { findChild<QPushButton*>(QStringLiteral("LibraryRename"))->click(); });
    add(items,tr("Delete..."),"LibraryDeleteItem",[this] { findChild<QPushButton*>(QStringLiteral("LibraryDelete"))->click(); });
    auto* generate=add(view,tr("Generate Thumbnails"),"LibraryGenerateThumbnails",[this] { generateThumbnails(); }); folders->addAction(generate); items->addAction(generate);
    auto* erase=add(view,tr("Delete Thumbnails"),"LibraryDeleteThumbnails",[this] { deleteThumbnails(); }); folders->addAction(erase); items->addAction(erase);
    auto* automatic=add(view,tr("Generate Thumbnails Automatically"),"LibraryAutoThumbnails",[this](bool checked) { setAutoThumbnails(checked); }); automatic->setCheckable(true); automatic->setChecked(settings().value(QStringLiteral("prefs/libraryAutoThumbnails"),true).toBool());
    add(view,tr("Thumbnails"),"LibraryThumbnails",[this] { setItemsView(0); });
    add(view,tr("List"),"LibraryList",[this] { setItemsView(2); });
    add(view,tr("Details"),"LibraryDetails",[this] { setItemsView(3); });
    m_items->setContextMenuPolicy(Qt::CustomContextMenu); connect(m_items,&QWidget::customContextMenuRequested,this,[this](QPoint const& point) { if(auto* item=m_items->itemAt(point)) m_items->setCurrentItem(item); showManagementMenu(false,point); });
    m_items->installEventFilter(this); m_folderList->installEventFilter(this);
}

void LibraryView::showManagementMenu(bool folder,QPoint const& point)
{
    auto* menu=findChild<QMenu*>(folder?QStringLiteral("LibraryFolderMenu"):QStringLiteral("LibraryItemMenu"));
    menu->exec((folder?m_folderList:m_items)->viewport()->mapToGlobal(point));
}
bool LibraryView::eventFilter(QObject* watched,QEvent* event)
{
    if((watched==m_items || watched==m_folderList) && (event->type()==QEvent::ShortcutOverride || event->type()==QEvent::KeyPress)) {
        auto* key=static_cast<QKeyEvent*>(event);
        // The Library's keys as Preferences > Keyboard Shortcuts set them (Refresh F5 and Rename F2 unless changed there).
        if(m_actions) {
            static struct { char const* shortcut; char const* item; char const* folder; } const keys[]={
                {"shortcut.libraryRefresh","LibraryRefresh","LibraryRefresh"},{"shortcut.libraryRename","LibraryRenameItem","LibraryRenameFolder"},
                {"shortcut.libraryThumbnails","LibraryThumbnails","LibraryThumbnails"},{"shortcut.libraryList","LibraryList","LibraryList"},
                {"shortcut.libraryDetails","LibraryDetails","LibraryDetails"}};
            QKeySequence const pressed(key->keyCombination());
            for(auto const& one : keys)
                for(ActionManager::Shortcut const& s : m_actions->shortcuts())
                    if(s.id==QLatin1String(one.shortcut) && !s.key.isEmpty() && s.key.matches(pressed)==QKeySequence::ExactMatch) {
                        event->accept();
                        if(event->type()==QEvent::KeyPress && !key->isAutoRepeat()) if(auto* action=findChild<QAction*>(QLatin1String(watched==m_items?one.item:one.folder))) action->trigger();
                        return true;
                    }
        }
        if(key->key()==Qt::Key_F5 && key->modifiers()==Qt::NoModifier && !m_actions) { event->accept(); if(event->type()==QEvent::KeyPress && !key->isAutoRepeat()) refreshFolders(); return true; }
        // Inside the lists, the clipboard keys and F2 work on the Library's items, not on the scene.
        char const* const command=key->modifiers()==Qt::ControlModifier ? (key->key()==Qt::Key_X ? "LibraryCut" : key->key()==Qt::Key_C ? "LibraryCopy" : key->key()==Qt::Key_V ? "LibraryPaste" : nullptr)
                                 : key->modifiers()==Qt::NoModifier && key->key()==Qt::Key_F2 && !m_actions ? (watched==m_items ? "LibraryRenameItem" : "LibraryRenameFolder") : nullptr;
        if(command) { event->accept(); if(event->type()==QEvent::KeyPress && !key->isAutoRepeat()) if(auto* action=findChild<QAction*>(QLatin1String(command))) action->trigger(); return true; }
    }
    return QWidget::eventFilter(watched,event);
}
void LibraryView::generateThumbnails() { m_thumbnails.clear(); QScopedValueRollback<bool> force(m_forceThumbnails,true); refresh(); }
void LibraryView::deleteThumbnails() { m_thumbnails.clear(); QScopedValueRollback<bool> suppress(m_suppressThumbnails,true); refresh(); }
void LibraryView::setAutoThumbnails(bool enabled)
{
    settings().setValue(QStringLiteral("prefs/libraryAutoThumbnails"),enabled);
    if(auto* action=findChild<QAction*>(QStringLiteral("LibraryAutoThumbnails"))) action->setChecked(enabled);
    refresh();
}
