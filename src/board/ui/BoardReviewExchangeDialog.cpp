// Eclipse - local, explicit file exchange for the existing manual Panel Review workflow.
#include "board/ui/BoardReviewExchangeDialog.h"

#include "board/model/BoardDocument.h"
#include "board/model/BoardReviewExchange.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QTemporaryFile>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <QUuid>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <memory>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
namespace Exchange = BoardReviewExchange;

QString tr(char const* text)
{
    return QCoreApplication::translate("BoardReviewExchangeDialog", text);
}

#ifdef Q_OS_WIN
wchar_t const* wide(QString const& path) { return reinterpret_cast<wchar_t const*>(path.utf16()); }

bool diskObject(DWORD attributes, bool directory)
{
    constexpr DWORD unsupported = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_DEVICE
        | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_ENCRYPTED;
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & unsupported)
        && bool(attributes & FILE_ATTRIBUTE_DIRECTORY) == directory;
}

struct PacketFolderPins {
    PacketFolderPins() = default;
    PacketFolderPins(PacketFolderPins const&) = delete;
    PacketFolderPins& operator=(PacketFolderPins const&) = delete;
    ~PacketFolderPins()
    {
        for (HANDLE const folder : folders)
            CloseHandle(folder);
    }

    bool add(QString const& path)
    {
        HANDLE const folder = CreateFileW(wide(QDir::toNativeSeparators(path)), FILE_READ_ATTRIBUTES,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                          FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (folder == INVALID_HANDLE_VALUE)
            return false;
        BY_HANDLE_FILE_INFORMATION info{};
        wchar_t filesystem[20]{};
        bool const root = folders.isEmpty();
        bool const valid = GetFileType(folder) == FILE_TYPE_DISK && GetFileInformationByHandle(folder, &info)
            && diskObject(info.dwFileAttributes, true)
            && (root ? GetVolumeInformationByHandleW(folder, nullptr, 0, nullptr, nullptr, nullptr,
                                                      filesystem, DWORD(std::size(filesystem))) && QString::fromWCharArray(filesystem) == u"NTFS"
                     : info.dwVolumeSerialNumber == volume);
        if (!valid) {
            CloseHandle(folder);
            return false;
        }
        volume = info.dwVolumeSerialNumber;
        // Keep each ancestor open without delete-sharing until the packet operation ends.
        folders.append(folder);
        return true;
    }

    QVector<HANDLE> folders;
    DWORD volume = 0;
};

QString physicalBinding(QString const& drive)
{
    wchar_t target[512]{};
    if (GetDriveTypeW(wide(QDir::toNativeSeparators(drive))) != DRIVE_FIXED
        || !QueryDosDeviceW(wide(drive.first(2)), target, DWORD(std::size(target))))
        return {};
    QString const mapping = QString::fromWCharArray(target);
    QStringView const prefix(u"\\Device\\HarddiskVolume");
    if (!mapping.startsWith(prefix) || mapping.size() == prefix.size())
        return {};
    auto const number = QStringView(mapping).sliced(prefix.size());
    return std::all_of(number.cbegin(), number.cend(), [](QChar c) { return c >= u'0' && c <= u'9'; }) ? mapping : QString();
}
#else
struct PacketFolderPins {};
#endif

QString localPacketPath(QString const& selected, PacketFolderPins& pins)
{
    QString const path = QDir::fromNativeSeparators(selected);
    if (path.isEmpty() || path.startsWith(u"//") || path.size() > 240 || QDir::cleanPath(path) != path)
        return {};
#ifdef Q_OS_WIN
    if (path.size() < 4 || !QStringView(u"ABCDEFGHIJKLMNOPQRSTUVWXYZ").contains(path[0].toUpper())
        || path[1] != u':' || path[2] != u'/' || path.sliced(2).contains(u':'))
        return {};
    QString top = path.first(3);
    QString const drive = top;
    QString const binding = physicalBinding(drive);
    if (binding.isEmpty() || !pins.add(drive))
        return {};
    auto parts = path.sliced(3).split(u'/');
#else
    if (!path.startsWith(u'/'))
        return {};
    Q_UNUSED(pins);
    QString top = QStringLiteral("/");
    auto parts = path.sliced(1).split(u'/');
#endif
    QString const leaf = parts.takeLast();
    if (!leaf.endsWith(u".ecrmarks", Qt::CaseInsensitive) || !BoardProject::validName(leaf))
        return {};
    for (QString const& part : parts) {
        if (!BoardProject::validName(part))
            return {};
        if (!top.endsWith(u'/'))
            top += u'/';
        top += part;
#ifdef Q_OS_WIN
        if (!pins.add(top))
            return {};
#else
        QFileInfo const directory(top);
        if (!directory.isDir() || directory.isSymLink())
            return {};
#endif
    }
#ifdef Q_OS_WIN
    if (physicalBinding(drive) != binding)
        return {};
#endif
    return path;
}

QByteArray readPacket(QString const& chosen)
{
    PacketFolderPins pins;
    QString const path = localPacketPath(chosen, pins);
    if (path.isEmpty())
        return {};
#ifdef Q_OS_WIN
    HANDLE const file = CreateFileW(wide(QDir::toNativeSeparators(path)), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};
    struct Close {
        HANDLE file;
        ~Close() { CloseHandle(file); }
    } const guard{file};
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileType(file) != FILE_TYPE_DISK || !GetFileInformationByHandle(file, &info) || !diskObject(info.dwFileAttributes, false)
        || info.nNumberOfLinks != 1 || info.nFileSizeHigh || !info.nFileSizeLow || quint64(info.nFileSizeLow) > quint64(Exchange::maxBytes))
        return {};
    wchar_t resolved[512]{};
    DWORD const length = GetFinalPathNameByHandleW(file, resolved, DWORD(std::size(resolved)), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length <= 4 || length >= DWORD(std::size(resolved)))
        return {};
    QString const actual = QString::fromWCharArray(resolved, length);
    if (!actual.startsWith(u"\\\\?\\") || QDir::fromNativeSeparators(actual.sliced(4)).compare(path, Qt::CaseInsensitive) != 0)
        return {};
    QByteArray bytes(qsizetype(info.nFileSizeLow), Qt::Uninitialized);
    DWORD actualBytes = 0;
    return ReadFile(file, bytes.data(), info.nFileSizeLow, &actualBytes, nullptr) && actualBytes == info.nFileSizeLow
        ? bytes : QByteArray();
#else
    QFileInfo const info(path);
    QFile file(path);
    if (!info.isFile() || info.isSymLink() || info.size() <= 0 || info.size() > Exchange::maxBytes || !file.open(QIODevice::ReadOnly))
        return {};
    auto const bytes = file.read(Exchange::maxBytes + 1);
    return bytes.size() <= Exchange::maxBytes && file.error() == QFileDevice::NoError ? bytes : QByteArray();
#endif
}

bool writePacket(QString const& chosen, QByteArray const& bytes)
{
    PacketFolderPins pins;
    QString const path = localPacketPath(chosen, pins);
    if (path.isEmpty() || bytes.isEmpty() || bytes.size() > Exchange::maxBytes)
        return false;
    QFileInfo const output(path);
    if (output.exists() || output.isSymLink() || output.isJunction())
        return false;
#ifdef Q_OS_WIN
    auto const temporary = output.absoluteDir().filePath(QStringLiteral(".eclipse-review-marks-")
                                                            + QUuid::createUuid().toString(QUuid::Id128));
    HANDLE const file = CreateFileW(wide(QDir::toNativeSeparators(temporary)), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    struct Unpublished {
        HANDLE file;
        bool published = false;
        ~Unpublished()
        {
            if (!published) {
                // Delete only the exact file created by this operation, never by its name.
                FILE_DISPOSITION_INFO remove{TRUE};
                SetFileInformationByHandle(file, FileDispositionInfo, &remove, sizeof(remove));
            }
            CloseHandle(file);
        }
    } stage{file};
    DWORD written = 0;
    if (!WriteFile(file, bytes.constData(), DWORD(bytes.size()), &written, nullptr) || qsizetype(written) != bytes.size()
        || !FlushFileBuffers(file))
        return false;
    QString const destination = QDir::toNativeSeparators(path);
    size_t const nameBytes = size_t(destination.size()) * sizeof(wchar_t);
    size_t const recordBytes = sizeof(FILE_RENAME_INFO) + nameBytes + sizeof(wchar_t);
    auto record = std::make_unique<std::byte[]>(recordBytes);
    auto* const rename = reinterpret_cast<FILE_RENAME_INFO*>(record.get());
    rename->ReplaceIfExists = FALSE;
    rename->RootDirectory = nullptr;
    rename->FileNameLength = DWORD(nameBytes);
    std::memcpy(rename->FileName, wide(destination), nameBytes);
    // One same-volume rename of the held file; a newly occupied name is never replaced.
    stage.published = SetFileInformationByHandle(file, FileRenameInfo, rename, DWORD(recordBytes));
    return stage.published;
#else
    QTemporaryFile prepared(output.absoluteDir().filePath(QStringLiteral(".eclipse-review-marks-XXXXXX")));
    if (!prepared.open() || prepared.write(bytes) != bytes.size() || !prepared.flush() || !prepared.rename(path))
        return false;
    prepared.setAutoRemove(false);
    return true;
#endif
}

QString initialLocation(BoardDocument const& document)
{
    return QFileInfo(document.packPath().isEmpty() ? document.path() : document.packPath()).absolutePath();
}

QLabel* note(QString const& text, QWidget& dialog)
{
    auto* const label = new QLabel(text, &dialog);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

void notice(QWidget& parent, QString const& message)
{
    QMessageBox box(QMessageBox::Information, tr("Review Marks"), message, QMessageBox::Ok, &parent);
    box.setObjectName(QStringLiteral("BoardReviewExchangeNotice"));
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

bool acceptMarks(QDialog& owner, Exchange::Preview const& plan, std::function<QString(Exchange::Status)> const& statusName)
{
    QDialog dialog(&owner);
    dialog.setObjectName(QStringLiteral("BoardReviewExchangePreview"));
    dialog.setWindowTitle(tr("Review Imported Marks"));
    auto* const column = new QVBoxLayout(&dialog);
    column->addWidget(note(tr("These are proposed manual marks from the file you chose. They do not verify that anyone checked the artwork. "
                             "Only unmarked panels can receive a mark. No local mark will be overwritten or cleared."), dialog));
    auto* const rows = new QTreeWidget(&dialog);
    rows->setObjectName(QStringLiteral("BoardReviewExchangeRows"));
    rows->setAccessibleName(tr("Destination panels, current status, incoming status, and proposed result"));
    rows->setHeaderLabels({tr("Destination"), tr("Current"), tr("Incoming"), tr("Result")});
    rows->setUniformRowHeights(true);
    rows->setRootIsDecorated(false);
    rows->setMinimumHeight(88);
    rows->header()->setMinimumSectionSize(50);
    rows->header()->setSectionResizeMode(QHeaderView::Stretch);
    qsizetype eligible = 0;
    for (auto const& row : plan.rows) {
        QString outcome;
        switch (row.action) {
        case Exchange::Row::Action::Apply:   outcome = tr("Apply"); ++eligible; break;
        case Exchange::Row::Action::AlreadySet: outcome = tr("Already set"); break;
        case Exchange::Row::Action::KeepLocal: outcome = tr("Keep local mark"); break;
        }
        auto* const item = new QTreeWidgetItem(rows, {tr("Scene %1, Panel %2").arg(row.scene + 1).arg(row.panel + 1),
                                                    statusName(row.current), statusName(row.proposed), outcome});
        for (int n = 0; n < rows->columnCount(); ++n)
            item->setToolTip(n, QStringLiteral("<span>%1</span>").arg(item->text(n).toHtmlEscaped()));
    }
    column->addWidget(rows, 1);
    auto* const summary = note(tr("%1 of %2 incoming marks can be applied in one Undo step. Nothing has been changed.")
                                   .arg(eligible).arg(plan.rows.size()), dialog);
    summary->setObjectName(QStringLiteral("BoardReviewExchangeSummary"));
    column->addWidget(summary);
    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* const apply = buttons->addButton(tr("Apply Eligible Marks"), QDialogButtonBox::AcceptRole);
    apply->setObjectName(QStringLiteral("BoardReviewExchangeApply"));
    apply->setAutoDefault(false);
    apply->setEnabled(eligible > 0);
    auto* const cancel = buttons->button(QDialogButtonBox::Cancel);
    cancel->setDefault(true);
    cancel->setFocus();
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    column->addWidget(buttons);
    dialog.resize(QSize(586, 400).boundedTo(owner.screen()->availableGeometry().size() - QSize(24, 32)));
    return dialog.exec() == QDialog::Accepted && eligible > 0;
}
}

namespace BoardReviewExchangeDialog {

void attach(QToolButton& button, QDialog& review, BoardDocument& document, std::function<QString()> blocked,
            std::function<QString(BoardPanel::ReviewStatus)> statusName, std::function<void(QString const&, bool)> report)
{
    button.setObjectName(QStringLiteral("BoardReviewExchangeButton"));
    button.setText(tr("Exchange"));
    button.setAccessibleName(tr("Offline Review Marks Exchange"));
    button.setToolTip(tr("Set up, save, or review a local Review Marks file. Nothing is sent."));
    button.setPopupMode(QToolButton::InstantPopup);
    button.setFocusPolicy(Qt::StrongFocus);
    auto* const menu = new QMenu(&button);
    menu->setObjectName(QStringLiteral("BoardReviewExchangeMenu"));
    button.setMenu(menu);
    auto* const setup = menu->addAction(tr("Set Up Review Cut..."));
    setup->setObjectName(QStringLiteral("BoardReviewExchangeSetup"));
    auto* const save = menu->addAction(tr("Save Review Marks..."));
    save->setObjectName(QStringLiteral("BoardReviewExchangeSave"));
    auto* const read = menu->addAction(tr("Review Imported Marks..."));
    read->setObjectName(QStringLiteral("BoardReviewExchangeRead"));
    auto restore = [&review, &button] {
        review.activateWindow();
        button.setFocus(Qt::OtherFocusReason);
    };
    auto problem = [&review, restore](QString const& issue) {
        notice(review, issue);
        restore();
    };
    QObject::connect(menu, &QMenu::aboutToShow, &review, [&document, setup, save, read, blocked] {
        bool const active = blocked().isEmpty();
        bool const identified = Exchange::hasIdentities(document.project());
        setup->setEnabled(active && !identified);
        save->setEnabled(active && identified);
        read->setEnabled(active && identified);
    });
    QObject::connect(setup, &QAction::triggered, &review, [&review, &document, blocked, problem, restore, report] {
        if (QString const issue = blocked(); !issue.isEmpty()) {
            problem(issue);
            return;
        }
        if (QString const issue = Exchange::setupProblem(document.project()); !issue.isEmpty()) {
            problem(issue);
            return;
        }
        QMessageBox confirm(QMessageBox::Question, tr("Set Up Review Cut"),
            tr("This adds a new set of local review identities in one Undo step, without changing any marks. "
               "Save the storyboard and give reviewers a copy of that saved cut before exchanging marks. "
               "Older versions can open it, but re-saving there can remove the identities."),
            QMessageBox::Yes | QMessageBox::Cancel, &review);
        confirm.setObjectName(QStringLiteral("BoardReviewExchangeSetUpConfirm"));
        confirm.setTextFormat(Qt::PlainText);
        confirm.setDefaultButton(QMessageBox::Cancel);
        confirm.button(QMessageBox::Yes)->setText(tr("Set Up"));
        if (confirm.exec() != QMessageBox::Yes) {
            restore();
            return;
        }
        if (QString const issue = blocked(); !issue.isEmpty()) {
            problem(issue);
            return;
        }
        QString issue;
        if (!document.setUpReviewExchange(&issue)) {
            problem(issue);
            return;
        }
        report(tr("Review cut set up. Save the storyboard before giving another reviewer a copy."), true);
    });
    QObject::connect(save, &QAction::triggered, &review, [&review, &document, blocked, problem, restore, report] {
        QString issue = blocked();
        auto const bytes = issue.isEmpty() ? Exchange::exportMarks(document.project(), &issue) : QByteArray();
        if (bytes.isEmpty()) {
            problem(issue);
            return;
        }
        QFileDialog chooser(&review, tr("Save Review Marks"), initialLocation(document), tr("Review Marks (*.ecrmarks)"));
        chooser.setAcceptMode(QFileDialog::AcceptSave);
        chooser.setFileMode(QFileDialog::AnyFile);
        chooser.setDefaultSuffix(QStringLiteral("ecrmarks"));
        chooser.setOption(QFileDialog::DontConfirmOverwrite);
        chooser.setOption(QFileDialog::DontResolveSymlinks);
        chooser.selectFile(document.project().name.left(78).trimmed() + QStringLiteral(" - ") + tr("Review Marks") + QStringLiteral(".ecrmarks"));
        if (chooser.exec() != QDialog::Accepted) {
            restore();
            return;
        }
        if (QString const why = blocked(); !why.isEmpty()) {
            problem(why);
            return;
        }
        if (Exchange::exportMarks(document.project(), &issue) != bytes) {
            problem(tr("The storyboard or its marks changed. Open Save Review Marks again."));
            return;
        }
        QString const selected = chooser.selectedFiles().value(0);
        if (!writePacket(selected, bytes)) {
            problem(tr("Choose a new .ecrmarks file in an ordinary local folder. Existing files are never replaced, and storage links are not supported."));
            return;
        }
        report(tr("Review Marks saved locally. Nothing was sent and the storyboard was not saved."), false);
        restore();
    });
    QObject::connect(read, &QAction::triggered, &review, [&review, &document, blocked, problem, restore, statusName, report] {
        if (QString const why = blocked(); !why.isEmpty()) {
            problem(why);
            return;
        }
        QString const selected = QFileDialog::getOpenFileName(&review, tr("Review Imported Marks"), initialLocation(document),
                                                              tr("Review Marks (*.ecrmarks)"), nullptr, QFileDialog::DontResolveSymlinks);
        if (selected.isEmpty()) {
            restore();
            return;
        }
        if (QString const why = blocked(); !why.isEmpty()) {
            problem(why);
            return;
        }
        QString issue;
        auto const bytes = readPacket(selected);
        auto const packet = Exchange::parse(bytes, &issue);
        if (!packet) {
            problem(issue);
            return;
        }
        auto const plan = Exchange::inspect(document.project(), *packet);
        if (!plan.issue.isEmpty()) {
            problem(plan.issue);
            return;
        }
        if (!acceptMarks(review, plan, statusName)) {
            restore();
            return;
        }
        if (QString const why = blocked(); !why.isEmpty()) {
            problem(why);
            return;
        }
        if (readPacket(selected) != bytes) {
            problem(tr("The Review Marks file changed. Open the import again. No marks were changed."));
            return;
        }
        if (!document.applyReviewExchange(*packet, plan, &issue)) {
            problem(issue);
            return;
        }
        report(tr("Imported review marks on eligible panels. Save the storyboard to keep them."), true);
    });
}

} // namespace BoardReviewExchangeDialog
