// Eclipse - preview an editable copy without saving or switching the currently open scene.
#include "animation/ui/window/MainWindow.h"

#include "animation/ui/io/PortableSceneCopy.h"
#include "canvas/Canvas.h"
#include "model/document/Commands.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QStatusBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

void MainWindow::onActionPreparePortableSceneCopy()
{
    if (QApplication::activeModalWidget())
        return;
    auto unavailable = [this]() -> QString {
        if (m_playTimer.isActive())
            return tr("Pause playback before preparing a portable copy.");
        if (hasSceneTextEditor())
            return tr("Finish or cancel the text in Camera or Drawing first. Return finishes it; Escape cancels it. Nothing was saved.");
        if (m_canvas->planeInputActive() || (drawingWindowView() && drawingWindowView()->planeInputActive()))
            return tr("Finish or cancel the drawing gesture before preparing a portable copy.");
        if (m_path.isEmpty() || !m_dbScene.isEmpty() || m_dbReadOnly || editingTemplate() || m_document->insideSymbol())
            return tr("Open a standalone Animation scene saved in an ordinary local folder first.");
        return {};
    };
    auto const title = tr("Prepare Portable Scene Copy");
    if (QString const reason = unavailable(); !reason.isEmpty()) {
        QMessageBox box(QMessageBox::Information, title, reason, QMessageBox::Ok, this);
        box.setObjectName(QStringLiteral("PortableSceneCopyUnavailable"));
        box.setTextFormat(Qt::PlainText);
        box.exec();
        return;
    }

    QString const original = m_path;
    portable_scene::Plan plan(m_document->scene(), original);
    bool changed = false, chosen = false;
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("PortableSceneCopyDialog"));
    dialog.setWindowTitle(title);
    dialog.setWindowModality(Qt::WindowModal);
    auto* const layout = new QVBoxLayout(&dialog);
    auto addText = [&](QString const& text, QString const& name = QString()) {
        auto* const label = new QLabel(text, &dialog);
        label->setObjectName(name);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        layout->addWidget(label);
        return label;
    };
    auto const issue = plan.problem();
    addText(issue.isEmpty()
        ? tr("Create an editable copy from the open scene, including finished edits not yet saved. "
             "The original stays open and is not saved. The copy does not carry your window layout or unused files.")
        : tr("A portable copy is not available for this scene. Nothing was written."));
    if (!issue.isEmpty())
        addText(issue, QStringLiteral("PortableSceneCopyProblem"));

    auto* const buttons = new QDialogButtonBox(issue.isEmpty() ? QDialogButtonBox::Cancel : QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (issue.isEmpty()) {
        auto* const table = new QTreeWidget(&dialog);
        table->setObjectName(QStringLiteral("PortableSceneCopyItems"));
        table->setAccessibleName(tr("What the portable copy will contain"));
        table->setHeaderLabels({tr("In the open scene"), tr("In the new copy")});
        table->setRootIsDecorated(false);
        table->setUniformRowHeights(true);
        table->header()->setMinimumSectionSize(75);
        table->header()->setSectionResizeMode(QHeaderView::Stretch);
        table->setMinimumHeight(92);
        for (auto const& row : plan.rows()) {
            auto* const item = new QTreeWidgetItem(table, {row.item, row.copy});
            item->setToolTip(0, QStringLiteral("<span>%1</span>").arg(row.item.toHtmlEscaped()));
            item->setToolTip(1, QStringLiteral("<span>%1</span>").arg(row.copy.toHtmlEscaped()));
        }
        layout->addWidget(table, 1);
        addText(tr("WAVs are copied in full, once per source file. Clip trims and timing are kept. A new folder is required."));

        auto* const form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        auto* const destination = new QLineEdit(&dialog);
        destination->setObjectName(QStringLiteral("PortableSceneCopyParent"));
        destination->setReadOnly(true);
        destination->setPlaceholderText(tr("Choose an existing local folder"));
        auto* const browse = new QPushButton(tr("Choose Folder..."), &dialog);
        browse->setObjectName(QStringLiteral("PortableSceneCopyChooseParent"));
        browse->setAutoDefault(false);
        auto* const placement = new QHBoxLayout;
        placement->addWidget(destination, 1);
        placement->addWidget(browse);
        auto* const parentLabel = new QLabel(tr("Place the copy in"), &dialog);
        parentLabel->setBuddy(browse);
        form->addRow(parentLabel, placement);
        auto* const name = new QLineEdit(QFileInfo(original).completeBaseName().left(53) + tr(" - Portable"), &dialog);
        name->setObjectName(QStringLiteral("PortableSceneCopyName"));
        name->setMaxLength(70);
        name->setClearButtonEnabled(true);
        form->addRow(tr("New folder name"), name);
        layout->addLayout(form);
        auto* const explanation = addText(QString(), QStringLiteral("PortableSceneCopyResult"));
        explanation->hide();

        auto* const create = buttons->addButton(tr("Create Copy"), QDialogButtonBox::ActionRole);
        create->setObjectName(QStringLiteral("PortableSceneCopyCreate"));
        create->setAutoDefault(false);
        create->setEnabled(false);
        buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
        auto report = [&](QString const& message) {
            explanation->setText(message);
            explanation->setVisible(!message.isEmpty());
        };
        auto update = [&] {
            create->setEnabled(chosen && !changed && !name->text().trimmed().isEmpty());
        };
        connect(m_document, &Document::changed, &dialog, [&] {
            changed = true;
            update();
            report(tr("The open scene changed. Close this review and open it again."));
        });
        connect(name, &QLineEdit::textChanged, &dialog, [&] {
            update();
            if (!changed)
                report({});
        });
        connect(browse, &QPushButton::clicked, &dialog, [&] {
            QString const selected = QFileDialog::getExistingDirectory(&dialog, tr("Choose Where to Put the Portable Copy"),
                chosen ? destination->text() : QFileInfo(QFileInfo(original).absolutePath()).absolutePath());
            dialog.activateWindow();
            if (selected.isEmpty() || changed) {
                browse->setFocus(Qt::OtherFocusReason);
                return;
            }
            QString const why = plan.selectParent(selected);
            chosen = why.isEmpty();
            destination->setText(chosen ? QDir::toNativeSeparators(selected) : QString());
            destination->setCursorPosition(0);
            update();
            report(why);
            if (chosen) {
                name->setFocus(Qt::OtherFocusReason);
                name->selectAll();
            } else {
                browse->setFocus(Qt::OtherFocusReason);
            }
        });
        connect(create, &QPushButton::clicked, &dialog, [&] {
            if (changed || m_path != original) {
                report(tr("The open scene changed. Close this review and open it again."));
                return;
            }
            if (QString const blocked = unavailable(); !blocked.isEmpty()) {
                report(blocked);
                return;
            }
            if (QString const reason = plan.publish(name->text()); !reason.isEmpty()) {
                report(reason);
                return;
            }
            dialog.accept();
        });
        browse->setFocus(Qt::OtherFocusReason);
    }
    layout->addWidget(buttons);
    QSize const work = screen()->availableGeometry().size();
    dialog.resize(std::min(620, std::max(360, work.width() - 30)), std::min(400, std::max(300, work.height() - 35)));
    if (dialog.exec() == QDialog::Accepted && !plan.output().isEmpty())
        statusBar()->showMessage(tr("Created portable scene copy: %1").arg(QDir::toNativeSeparators(plan.output())), 8000);
}
