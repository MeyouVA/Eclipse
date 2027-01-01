#include "launcher/WelcomeDialog.h"
#include "launcher/BoardWelcomePage.h"
#include "launcher/WelcomeLayout.h"
#include "actions/config/ConfigFile.h"
#include "actions/theme/AppSettings.h"

#include "actions/theme/Theme.h"
#include <QComboBox>
#include <QDir>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QStandardPaths>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

// The picture across the top: the sun behind the moon, and the name.
namespace {
class Banner : public QWidget {
public:
    explicit Banner(QWidget* parent) : QWidget(parent) { setFixedHeight(104); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QLinearGradient sky(0, 0, width(), 0);
        sky.setColorAt(0.0, QColor(0x0e, 0x0f, 0x13));
        sky.setColorAt(0.5, QColor(0x1b, 0x1e, 0x25));
        sky.setColorAt(1.0, QColor(0x0e, 0x0f, 0x13));
        painter.fillRect(rect(), sky);

        QFont font = painter.font();
        font.setPixelSize(40);
        font.setBold(true);
        double const spacing = 7.0;
        font.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
        painter.setFont(font);
        QString const name = QStringLiteral("ECLIPSE");
        // (The space after the last letter is not part of the name's width.)
        double const textWidth = painter.fontMetrics().horizontalAdvance(name) - spacing;
        double const radius = 28.0, gap = 26.0;
        double const left = (width() - (2 * radius + gap + textWidth)) / 2.0;
        QPointF const sun(left + radius, height() / 2.0);
        QRectF const title(left + 2 * radius + gap, 0, textWidth + 2 * spacing, height());

        // A wide teal haze over the sky.
        QRadialGradient haze(sun, radius * 6.0);
        haze.setColorAt(0.0, QColor(69, 196, 214, 72));
        haze.setColorAt(0.5, QColor(69, 196, 214, 22));
        haze.setColorAt(1.0, QColor(69, 196, 214, 0));
        painter.fillRect(rect(), haze);

        // Stars: always the same ones, for a given width; none behind the name or in the glow.
        painter.setPen(Qt::NoPen);
        QRectF const clear = title.adjusted(-2 * radius - gap - 14, 18, 8, -18);
        quint32 seed = 0x9e3779b9u;
        auto next = [&seed] { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return double(seed % 10000u) / 10000.0; };
        for (int i = 0; i < width() / 8; ++i) {
            QPointF const at(next() * width(), next() * (height() - 4));
            double const bright = next();
            if (clear.contains(at))
                continue;
            double const size = 0.4 + bright * bright * 1.0;
            painter.setBrush(QColor(214, 226, 240, 45 + int(bright * 150)));
            painter.drawEllipse(at, size, size);
        }

        // The light round the edge, then the dark disc that hides the rest.
        QRadialGradient glow(sun, radius * 1.8);
        glow.setColorAt(0.52, QColor(255, 226, 168, 245));
        glow.setColorAt(0.60, QColor(255, 197, 107, 150));
        glow.setColorAt(0.76, QColor(255, 170, 80, 48));
        glow.setColorAt(1.0, QColor(255, 170, 80, 0));
        painter.setBrush(glow);
        painter.drawEllipse(sun, radius * 1.8, radius * 1.8);
        painter.setBrush(QColor(0x0c, 0x0e, 0x16));
        painter.drawEllipse(sun + QPointF(1.8, -1.1), radius, radius);
        // The last of the sun at the edge, where the disc leaves it.
        QPointF const bead = sun + QPointF(-0.854, 0.52) * (radius + 1.0);
        QRadialGradient spark(bead, 8.0);
        spark.setColorAt(0.0, QColor(255, 252, 240, 255));
        spark.setColorAt(0.25, QColor(255, 244, 214, 235));
        spark.setColorAt(0.5, QColor(255, 214, 140, 90));
        spark.setColorAt(1.0, QColor(255, 197, 107, 0));
        painter.setBrush(spark);
        painter.drawEllipse(bead, 8.0, 8.0);

        painter.setPen(QColor(0xf2, 0xf4, 0xf8));
        painter.drawText(title, Qt::AlignVCenter | Qt::AlignLeft, name);

        // The same gold-to-teal lane as over a tab in front.
        QLinearGradient lane(0, 0, width(), 0);
        lane.setColorAt(0.0, QColor(0xff, 0xc5, 0x6b));
        lane.setColorAt(0.55, QColor(0x45, 0xc4, 0xd6));
        lane.setColorAt(1.0, QColor(0x45, 0xc4, 0xd6));
        painter.fillRect(QRectF(0, height() - 2, width(), 2), lane);
    }
};
}  // namespace

WelcomeDialog::WelcomeDialog(QString const& resourceDirectory, QWidget* parent, bool newSceneOnly)
    : WelcomeDialog(resourceDirectory, newSceneOnly ? Mode::NewScene : Mode::Animation, parent)
{
}

WelcomeDialog::WelcomeDialog(QString const& resourceDirectory, Mode mode, QWidget* parent)
    : QDialog(parent), m_resources(resourceDirectory)
{
    setWindowTitle(tr("Welcome to Eclipse"));
    setObjectName(QStringLiteral("WelcomeDialog"));

    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);
    bool const newSceneOnly = mode == Mode::NewScene;
    if (!newSceneOnly)
        all->addWidget(new Banner(this));
    auto boardPage = [this](QWidget* owner) {
        auto* page = new BoardWelcomePage(m_resources, owner);
        connect(page, &BoardWelcomePage::projectChosen, this, [this](QString const& path) {
            m_choice = OpenBoardProject;
            m_path = path;
            accept();
        });
        return page;
    };
    if (mode == Mode::Storyboard) {
        setWindowTitle(tr("Eclipse Storyboard"));
        auto* page = boardPage(this);
        all->addWidget(page);
        page->findChild<QPushButton*>(QStringLiteral("CreateBoardProject"))->setDefault(true);
        page->findChild<QLineEdit*>(QStringLiteral("BoardProjectName"))->setFocus();
        resize(sizeHint().expandedTo(QSize(680, 440)));
        return;
    }

    QTabWidget* tabs = nullptr;
    QWidget* animation = this;
    if (mode == Mode::Launcher) {
        setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint
                       | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
        tabs = new QTabWidget(this);
        tabs->setObjectName(QStringLiteral("WelcomeTabs"));
        all->addWidget(tabs, 1);
        animation = new QWidget(tabs);
    }

    auto readOnly = [animation](char const* name) {
        QLineEdit* const box = new QLineEdit(animation);
        box->setObjectName(QLatin1String(name));
        box->setReadOnly(true);
        box->setFocusPolicy(Qt::NoFocus);
        box->setFixedWidth(70);
        return box;
    };

    // ---- a new scene ----
    QGroupBox* const createBox = new QGroupBox(tr("Create a New Scene"), animation);
    m_name = new QLineEdit(tr("NewScene"), createBox);
    m_name->setObjectName(QStringLiteral("SceneName"));
    QPushButton* const createButton = new QPushButton(tr("Create Scene"), createBox);
    createButton->setObjectName(QStringLiteral("CreateScene"));
    createButton->setDefault(true);

    m_location = new QComboBox(createBox);
    m_location->setObjectName(QStringLiteral("Location"));
    m_location->setEditable(true);
    m_location->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_location->setMinimumContentsLength(24);
    QStringList places = settings().value(QStringLiteral("welcome/locations")).toStringList();
    QString const documents = QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    if (!places.contains(documents))
        places << documents;
    m_location->addItems(places);
    m_location->lineEdit()->setCursorPosition(0);  // a long path shows its start, not its end
    QPushButton* const browseButton = new QPushButton(tr("Browse..."), createBox);

    m_size = new QComboBox(createBox);
    m_size->setObjectName(QStringLiteral("CameraSize"));
    m_size->setMaxVisibleItems(10);
    m_size->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_size->setMinimumContentsLength(18);
    QToolButton* const add = new QToolButton(createBox);
    add->setObjectName(QStringLiteral("AddResolution"));
    add->setText(QStringLiteral("+"));
    Theme::face(*add, "misc/add", 14);
    add->setAutoRaise(true);
    add->setFocusPolicy(Qt::StrongFocus);
    add->setAccessibleName(tr("Add a custom camera size"));
    add->setToolTip(tr("Make a camera size of your own."));
    m_remove = new QToolButton(createBox);
    m_remove->setObjectName(QStringLiteral("RemoveResolution"));
    m_remove->setText(QString(QChar(0x2212)));
    Theme::face(*m_remove, "misc/remove", 14);
    m_remove->setAutoRaise(true);
    m_remove->setFocusPolicy(Qt::StrongFocus);
    m_remove->setAccessibleName(tr("Remove the selected custom camera size"));
    m_remove->setToolTip(tr("Remove this camera size. Only the ones you made can be removed."));
    m_width = readOnly("Width");
    m_height = readOnly("Height");
    m_fps = readOnly("FrameRate");
    m_fov = readOnly("FieldOfView");

    QHBoxLayout* const sizeButtons = new QHBoxLayout;
    sizeButtons->addWidget(add);
    sizeButtons->addWidget(m_remove);
    sizeButtons->addStretch(1);

    QGridLayout* const grid = new QGridLayout(createBox);
    grid->setContentsMargins(12, 14, 12, 12);
    grid->setVerticalSpacing(8);
    auto label = [&](QString const& text, int row, QWidget* field) {
        QLabel* const l = new QLabel(text, createBox);
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        l->setBuddy(field);
        grid->addWidget(l, row, 0);
    };
    label(tr("Name:"), 0, m_name);
    grid->addWidget(m_name, 0, 1, 1, 2);
    label(tr("Location:"), 1, m_location);
    grid->addWidget(m_location, 1, 1);
    grid->addWidget(browseButton, 1, 2);
    label(tr("Camera Size:"), 2, m_size);
    grid->addWidget(m_size, 2, 1);
    grid->addLayout(sizeButtons, 2, 2);
    label(tr("Width:"), 3, m_width);
    grid->addWidget(m_width, 3, 1, Qt::AlignLeft);
    label(tr("Height:"), 4, m_height);
    grid->addWidget(m_height, 4, 1, Qt::AlignLeft);
    label(tr("Frame Rate:"), 5, m_fps);
    grid->addWidget(m_fps, 5, 1, Qt::AlignLeft);
    label(tr("Field of View:"), 6, m_fov);
    grid->addWidget(m_fov, 6, 1, Qt::AlignLeft);
    auto* const locationHint = new QLabel(tr("Eclipse creates a scene folder in the selected location."), createBox);
    locationHint->setWordWrap(true);
    grid->addWidget(locationHint, 7, 0, 1, 3);
    grid->addWidget(createButton, 8, 0, 1, 3, Qt::AlignRight);
    grid->setColumnStretch(1, 1);

    // ---- a scene there already is ----
    QGroupBox* const openBox = new QGroupBox(tr("Recent Scenes"), animation);
    m_recent = new QListWidget(openBox);
    m_recent->setObjectName(QStringLiteral("RecentScenes"));
    m_recent->setAccessibleName(tr("Recent scenes"));
    m_recent->setFrameShape(QFrame::NoFrame);
    m_recent->setMinimumWidth(170);
    for (QString const& path : settings().value(QStringLiteral("recentFiles")).toStringList()) {
        QFileInfo const file(path);
        if (!file.isFile())
            continue;
        QListWidgetItem* const item = new QListWidgetItem(file.completeBaseName(), m_recent);
        item->setData(Qt::UserRole, path);
        item->setToolTip(QDir::toNativeSeparators(path));
    }
    auto* const empty = new QLabel(tr("Recently opened scenes will appear here."), openBox);
    empty->setObjectName(QStringLiteral("WelcomeSceneRecentEmpty"));
    empty->setWordWrap(true);
    empty->setVisible(m_recent->count() == 0);
    m_recent->setVisible(m_recent->count() != 0);
    QPushButton* const openButton = new QPushButton(tr("Open Scene..."), openBox);
    openButton->setObjectName(QStringLiteral("OpenScene"));
    openButton->setAutoDefault(false);
    browseButton->setAutoDefault(false);
    QVBoxLayout* const openLayout = new QVBoxLayout(openBox);
    openLayout->setContentsMargins(12, 14, 12, 12);
    openLayout->setSpacing(8);
    openLayout->addWidget(openButton, 0, Qt::AlignLeft);
    openLayout->addWidget(empty);
    openLayout->addWidget(m_recent);

    // ---- help ----
    QGroupBox* const helpBox = new QGroupBox(tr("Get Help"), openBox);
    helpBox->setObjectName(QStringLiteral("WelcomeHelp"));
    helpBox->setFlat(true);  // (A rule, not a box in the box.)
    QVBoxLayout* const helpLayout = new QVBoxLayout(helpBox);
    QLabel* const question = new QLabel(tr("Learn how to make your first scene."), helpBox);
    question->setWordWrap(true);
    helpLayout->addWidget(question);
    QHBoxLayout* const helpButtons = new QHBoxLayout;
    auto helpButton = [&](QString const& text, QString const& name, QString const& topic) {
        QPushButton* const b = new QPushButton(text, helpBox);
        b->setObjectName(name);
        b->setAutoDefault(false);
        helpButtons->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, topic] {
            m_choice = ShowHelp;
            m_helpTopic = topic;
            accept();
        });
    };
    helpButton(tr("Getting Started"), QStringLiteral("WelcomeGettingStarted"), QStringLiteral("start.html"));
    helpButton(tr("Get Help"), QStringLiteral("WelcomeGetHelp"), QStringLiteral("index.html"));
    helpLayout->addLayout(helpButtons);
    // Video tutorials, where links.conf has a place for them.
    ConfigFile const links(QDir(m_resources).filePath(QStringLiteral("links.conf")));
    if (QString const tutorials = links.value(QStringLiteral("links"), QStringLiteral("tutorials")); !tutorials.isEmpty()) {
        QLabel* const videos = new QLabel(QStringLiteral("<a href=\"%1\"><b>%2</b></a><br>%3").arg(tutorials.toHtmlEscaped(), tr("Watch Video Tutorials"),
                                                                                                tr("Learn Eclipse at your own pace online.")),
                                          helpBox);
        videos->setObjectName(QStringLiteral("WelcomeTutorials"));
        videos->setOpenExternalLinks(true);
        videos->setWordWrap(true);
        helpLayout->addWidget(videos);
    }
    if (m_recent->count() == 0)
        openLayout->addStretch(1);
    openLayout->addWidget(helpBox);

    if (newSceneOnly) {
        setWindowTitle(tr("New Scene"));
        openBox->hide();
        auto* const form = new QVBoxLayout;
        form->setContentsMargins(12, 12, 12, 12);
        createBox->setProperty("card", true);
        form->addWidget(createBox, 0, Qt::AlignTop);
        all->addLayout(form, 1);
    } else {
        auto* const page = tabs ? new QVBoxLayout(animation) : all;
        if (tabs)
            page->setContentsMargins(0, 0, 0, 0);
        WelcomeLayout::addCards(page, animation, createBox, openBox, "WelcomeAnimationContent");
    }

    QWidget::setTabOrder({m_name, m_location, browseButton, m_size, add, m_remove, createButton});
    if (!newSceneOnly)
        QWidget::setTabOrder({createButton, openButton, m_recent});

    QString defaultName;
    m_resolutions = resolutions(m_resources, &defaultName);
    fillResolutions(settings().value(QStringLiteral("welcome/resolution"), defaultName).toString());

    connect(m_size, &QComboBox::currentIndexChanged, this, [this] { showResolution(); });
    connect(add, &QToolButton::clicked, this, [this] { addResolution(); });
    connect(m_remove, &QToolButton::clicked, this, [this] { removeResolution(); });
    connect(browseButton, &QPushButton::clicked, this, [this] { browse(); });
    connect(createButton, &QPushButton::clicked, this, [this] { create(); });
    connect(openButton, &QPushButton::clicked, this, [this] { openOther(); });
    connect(m_recent, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) { openRecent(m_recent->row(item)); });

    m_name->selectAll();
    if (!tabs) {
        m_name->setFocus();
        setFixedSize(sizeHint().expandedTo(QSize(640, 420)));
        return;
    }
    tabs->addTab(animation, tr("Animation"));
    auto* board = boardPage(tabs);
    tabs->addTab(board, tr("Storyboard"));
    auto* boardCreate = board->findChild<QPushButton*>(QStringLiteral("CreateBoardProject"));
    auto* boardName = board->findChild<QLineEdit*>(QStringLiteral("BoardProjectName"));
    auto activate = [this, createButton, boardCreate, boardName](int index) {
        bool const storyboard = index == 1;
        settings().setValue(QStringLiteral("welcome/lastTab"), storyboard ? QStringLiteral("board") : QStringLiteral("animation"));
        (storyboard ? createButton : boardCreate)->setDefault(false);
        (storyboard ? boardCreate : createButton)->setDefault(true);
        (storyboard ? boardName : m_name)->setFocus();
    };
    tabs->setCurrentIndex(settings().value(QStringLiteral("welcome/lastTab")).toString() == QLatin1String("board") ? 1 : 0);
    activate(tabs->currentIndex());
    connect(tabs, &QTabWidget::currentChanged, this, activate);
    resize(sizeHint().expandedTo(QSize(700, 465)));
}
