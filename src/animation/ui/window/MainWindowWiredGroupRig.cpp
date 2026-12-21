#include "animation/ui/window/MainWindow.h"
#include "animation/ui/views/NodeView.h"
#include "model/document/Commands.h"
#include "model/scene/WiredGroupRig.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QStatusBar>

namespace {
void rigWarning(QWidget& owner, QString const& title, QString const& text)
{
    QMessageBox box(QMessageBox::Information, title, text, QMessageBox::Ok, &owner);
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

bool confirmRig(QWidget& owner, QString const& title, QString const& text, QString const& accept)
{
    QMessageBox box(QMessageBox::Question, title, text, QMessageBox::Ok | QMessageBox::Cancel, &owner);
    box.setTextFormat(Qt::PlainText);
    box.setDefaultButton(QMessageBox::Cancel);
    box.setEscapeButton(QMessageBox::Cancel);
    box.button(QMessageBox::Ok)->setText(accept);
    return box.exec() == QMessageBox::Ok;
}
}

void MainWindow::onActionWiredGroupRig(QString const& operation)
{
    bool const saving = operation == QLatin1String("save");
    if (!saving && operation != QLatin1String("insert"))
        return;
    if (m_wiredGroupDialog)
        return;
    QScopedValueRollback<bool> const working(m_wiredGroupDialog, true);
    QWidget& owner = *m_nodeView->window();
    QString const title = saving ? tr("Save Wired Group") : tr("Insert Wired Group");
    auto const eligible = [&] {
        if (editingTemplate() || m_document->insideSymbol() || m_nodeView->graphGroup()) {
            rigWarning(owner, title, tr("Return to the top level of the scene's Node View first."));
            return false;
        }
        if (hasSceneTextEditor()) {
            rigWarning(owner, title, tr("Finish or cancel the active text in Camera or Drawing first. Return finishes editing; Escape cancels it."));
            return false;
        }
        if (m_playTimer.isActive()) {
            rigWarning(owner, title, tr("Pause playback before using a wired group."));
            return false;
        }
        return true;
    };
    if (!eligible())
        return;
    if (!m_nodeView->graphMode()) {
        rigWarning(owner, title, tr("Use Wire the Graph by Hand in this scene first."));
        return;
    }
    QObject session;
    bool changed = false;
    connect(m_document, &Document::changed, &session, [&] { changed = true; });
    QString const project = m_path;
    int const insertionFrame = frame();
    auto const current = [&] {
        if (changed || m_path != project || (!saving && frame() != insertionFrame)) {
            rigWarning(owner, title, tr("The scene or insertion frame changed. Open the command again."));
            return false;
        }
        return eligible() && m_nodeView->graphMode();
    };

    QString const filter = tr("Eclipse Wired Groups (*.eclrig)");
    QString const directory = project.isEmpty() ? QString() : QFileInfo(project).absolutePath();
    QString error;
    if (saving) {
        auto const nodes = m_nodeView->pickedGraphNodes();
        if (nodes.size() != 1) {
            rigWarning(owner, title, tr("Select one top-level graph group before saving."));
            return;
        }
        auto const rig = WiredGroupRig::capture(m_document->scene(), nodes.front(), &error);
        if (!rig) {
            rigWarning(owner, title, error);
            return;
        }
        QString text = tr("Save %1?\n\nEditable vector art, parenting and %2 internal cables over %3 frames are included. "
                          "Solid palette colours become fixed colours. Scene cameras and the source palette are not copied.")
                           .arg(rig->name(), QString::number(rig->cables()), QString::number(rig->frames()));
        if (rig->omittedOutputs())
            text += tr("\n\nOutput cables to other nodes will not be included (%1).").arg(rig->omittedOutputs());
        if (!confirmRig(owner, title, text, tr("Choose File...")) || !current())
            return;
        QFileDialog chooser(&owner, title, directory, filter);
        chooser.setAcceptMode(QFileDialog::AcceptSave);
        chooser.setDefaultSuffix(QStringLiteral("eclrig"));
        chooser.setOption(QFileDialog::DontConfirmOverwrite);
        chooser.selectFile(tr("Wired Group") + QStringLiteral(".eclrig"));
        if (chooser.exec() != QDialog::Accepted || !current())
            return;
        QString const path = chooser.selectedFiles().value(0);
        if (!path.isEmpty() && !rig->save(path, &error))
            rigWarning(owner, title, error);
        else if (!path.isEmpty())
            statusBar()->showMessage(tr("Wired group saved as %1.").arg(QFileInfo(path).fileName()), 5000);
        return;
    }

    QString const path = QFileDialog::getOpenFileName(&owner, title, directory, filter);
    if (path.isEmpty() || !current())
        return;
    auto const rig = WiredGroupRig::load(path, &error);
    if (!rig) {
        rigWarning(owner, title, error);
        return;
    }
    Scene prepared;
    int const group = rig->prepareInsertion(m_document->scene(), insertionFrame, prepared, &error);
    if (!group) {
        rigWarning(owner, title, error);
        return;
    }
    QString const text = tr("Insert %1 at frame %2?\n\n%3 new layers and %4 internal cables will be added. "
                            "The group starts disconnected from the scene. Connect its output to the display chain in the Node View to see it.")
                            .arg(rig->name(), QString::number(insertionFrame + 1),
                                 QString::number(rig->layers()), QString::number(rig->cables()));
    if (!confirmRig(owner, title, text, tr("Insert")) || !current())
        return;
    m_document->editScene(tr("Insert Wired Group"), [&](Scene& scene) { scene = std::move(prepared); });
    m_nodeView->pickGraphNode(group);
    m_nodeView->onActionCentreOnSelection();
    statusBar()->showMessage(tr("Wired group inserted. Connect its output to display it."), 7000);
}
