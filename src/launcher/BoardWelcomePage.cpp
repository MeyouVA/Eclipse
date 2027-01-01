#include "launcher/BoardWelcomePage.h"
#include "launcher/WelcomeDialog.h"
#include "launcher/BoardFormatPicker.h"
#include "launcher/WelcomeLayout.h"
#include "actions/theme/AppSettings.h"
#include "board/model/BoardProject.h"

#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QVBoxLayout>

BoardWelcomePage::BoardWelcomePage(QString const& resources, QWidget* parent) : QWidget(parent)
{
    auto* create = new QGroupBox(tr("Create a New Project"), this);
    auto* form = new QGridLayout(create);
    form->setContentsMargins(12, 14, 12, 12);
    form->setVerticalSpacing(8);
    auto row = [create, form](int index, QString const& text, QWidget* widget, Qt::Alignment alignment = {}) {
        auto* label = new QLabel(text, create);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        label->setBuddy(widget);
        form->addWidget(label, index, 0);
        form->addWidget(widget, index, 1, alignment);
    };
    auto field = [create](char const* id, int maximum) {
        auto* edit = new QLineEdit(create);
        edit->setObjectName(QLatin1String(id));
        edit->setMaxLength(maximum);
        return edit;
    };
    m_name = field("BoardProjectName", 120);
    m_name->setText(tr("NewProject"));
    m_name->selectAll();
    m_directory = field("BoardProjectDirectory", 32767);
    QString const documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_directory->setText(settings().value(QStringLiteral("board/welcome/directory"), QDir::toNativeSeparators(documents)).toString());
    m_directory->setCursorPosition(0);
    m_title = field("BoardProjectTitle", 4096);
    m_title->setPlaceholderText(tr("Optional"));
    m_subtitle = field("BoardProjectSubtitle", 4096);
    m_subtitle->setPlaceholderText(tr("Optional"));

    auto* browse = new QPushButton(tr("Browse..."), create);
    browse->setAutoDefault(false);
    connect(browse, &QPushButton::clicked, this, [this] {
        QString const chosen = QFileDialog::getExistingDirectory(this, tr("Project Directory"), m_directory->text());
        if (!chosen.isEmpty())
            m_directory->setText(QDir::toNativeSeparators(chosen));
    });

    m_format = new BoardFormatPicker(resources, create);
    m_format->selectDefault();

    auto* createButton = new QPushButton(tr("Create Project"), create);
    createButton->setObjectName(QStringLiteral("CreateBoardProject"));
    row(0, tr("Project Name:"), m_name);
    row(1, tr("Location:"), m_directory);
    form->addWidget(browse, 1, 2);
    row(2, tr("Title:"), m_title);
    row(3, tr("Subtitle:"), m_subtitle);
    row(4, tr("Camera Size:"), m_format->presetRow());
    row(5, tr("Width:"), m_format->width(), Qt::AlignLeft);
    row(6, tr("Height:"), m_format->height(), Qt::AlignLeft);
    row(7, tr("Frame Rate:"), m_format->fps(), Qt::AlignLeft);
    row(8, tr("Aspect Ratio:"), m_format->aspect(), Qt::AlignLeft);
    auto* const locationHint = new QLabel(tr("Eclipse creates a project folder in the selected location."), create);
    locationHint->setWordWrap(true);
    form->addWidget(locationHint, 9, 0, 1, 3);
    form->addWidget(createButton, 10, 0, 1, 3, Qt::AlignRight);
    form->setColumnStretch(1, 1);
    connect(createButton, &QPushButton::clicked, this, &BoardWelcomePage::createProject);

    auto* recentBox = new QGroupBox(tr("Recent Projects"), this);
    auto* recentLayout = new QVBoxLayout(recentBox);
    recentLayout->setContentsMargins(12, 14, 12, 12);
    recentLayout->setSpacing(8);
    auto* recent = new QListWidget(recentBox);
    recent->setObjectName(QStringLiteral("RecentBoardProjects"));
    recent->setAccessibleName(tr("Recent projects"));
    recent->setFrameShape(QFrame::NoFrame);
    recent->setMinimumWidth(170);
    for (QString const& path : settings().value(QStringLiteral("board/recentProjects")).toStringList()) {
        if (!QFileInfo(path).isFile())
            continue;
        auto* item = new QListWidgetItem(QFileInfo(path).completeBaseName(), recent);
        item->setData(Qt::UserRole, path);
        item->setToolTip(QDir::toNativeSeparators(path));
    }
    auto* const empty = new QLabel(tr("Recently opened projects will appear here."), recentBox);
    empty->setObjectName(QStringLiteral("WelcomeBoardRecentEmpty"));
    empty->setWordWrap(true);
    empty->setVisible(recent->count() == 0);
    recent->setVisible(recent->count() != 0);
    connect(recent, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        openProject(item->data(Qt::UserRole).toString());
    });

    auto* open = new QPushButton(tr("Open Project..."), recentBox);
    open->setObjectName(QStringLiteral("OpenBoardProject"));
    open->setAutoDefault(false);
    recentLayout->addWidget(open, 0, Qt::AlignLeft);
    recentLayout->addWidget(empty);
    recentLayout->addWidget(recent);
    if (recent->count() == 0)
        recentLayout->addStretch(1);
    connect(open, &QPushButton::clicked, this, [this] {
        openProject(QFileDialog::getOpenFileName(this, tr("Open Project"), m_directory->text(),
                                                tr("Eclipse Storyboard (*.ecb *.ecbz)")));
    });

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    WelcomeLayout::addCards(layout, this, create, recentBox, "WelcomeStoryboardContent");
    QWidget::setTabOrder({m_name, m_directory, browse, m_title, m_subtitle});
    QWidget::setTabOrder({m_format->fps(), createButton, open, recent});
}

void BoardWelcomePage::createProject()
{
    BoardProject const project{m_name->text().trimmed(), m_title->text(), m_subtitle->text(),
                               m_format->width()->value(), m_format->height()->value(), m_format->fps()->value()};
    QString error;
    QString const directory = m_directory->text().trimmed();
    QString const path = project.create(directory, &error);
    if (path.isEmpty()) {
        QMessageBox::warning(this, tr("Eclipse Storyboard"), error);
        return;
    }
    settings().setValue(QStringLiteral("board/welcome/directory"), QDir::toNativeSeparators(QDir(directory).absolutePath()));
    emit projectChosen(path);
}

void BoardWelcomePage::openProject(QString const& path)
{
    if (path.isEmpty())
        return;
    BoardProject project;
    QString error;
    bool const packed = QFileInfo(path).suffix().compare(QLatin1String("ecbz"), Qt::CaseInsensitive) == 0;
    if (packed ? !QFileInfo(path).isFile() : !BoardProject::open(path, project, &error)) {
        if (packed)
            error = tr("The packed project file is missing.");
        QMessageBox::warning(this, tr("Eclipse Storyboard"), tr("Could not open the project:\n%1").arg(error));
        return;
    }
    emit projectChosen(path);
}
