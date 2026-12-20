#include "board/ui/export/BoardExport.h"
#include "board/model/BoardDocument.h"
#include "board/ui/BoardFrameNumbers.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QLabel>
#include <QLocale>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QStatusBar>
#include <QVBoxLayout>
#include <QXmlStreamWriter>

#include <optional>

namespace {
QString tr(char const* text)
{
    return QCoreApplication::translate("BoardReviewSheet", text);
}

struct Range {
    qsizetype first;
    qsizetype end; // exclusive
};

qint64 firstFrame(BoardProject const& project, BoardSpan const& span)
{
    return BoardFrameNumbers::display(project.startFrame, span.start);
}

qint64 lastFrame(BoardProject const& project, BoardSpan const& span)
{
    return BoardFrameNumbers::display(project.startFrame, qint64(span.start) + span.length - 1);
}

QString frameRange(qint64 first, qint64 last)
{
    return tr("Frames %1–%2 (inclusive)").arg(first).arg(last);
}

QString rangeSummary(BoardProject const& project, QVector<BoardSpan> const& spans, Range range)
{
    return tr("%1 · Panels: %2")
        .arg(frameRange(firstFrame(project, spans[range.first]), lastFrame(project, spans[range.end - 1])))
        .arg(range.end - range.first);
}

void authoredText(QXmlStreamWriter& html, QString const& element, QString const& text)
{
    html.writeStartElement(element);
    html.writeAttribute(QStringLiteral("dir"), QStringLiteral("auto"));
    html.writeCharacters(text);
    html.writeEndElement();
}

void writeSheet(QXmlStreamWriter& html, BoardProject const& project, QVector<BoardSpan> const& spans,
                Range range, QString const& scope)
{
    QString const& title = project.title.trimmed().isEmpty() ? project.name : project.title;
    html.setAutoFormatting(true);
    html.writeDTD(QStringLiteral("<!DOCTYPE html>"));
    html.writeStartElement(QStringLiteral("html"));
    html.writeStartElement(QStringLiteral("head"));
    html.writeEmptyElement(QStringLiteral("meta"));
    html.writeAttribute(QStringLiteral("charset"), QStringLiteral("utf-8"));
    html.writeEmptyElement(QStringLiteral("meta"));
    html.writeAttribute(QStringLiteral("http-equiv"), QStringLiteral("Content-Security-Policy"));
    html.writeAttribute(QStringLiteral("content"),
        QStringLiteral("default-src 'none'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'"));
    html.writeEmptyElement(QStringLiteral("meta"));
    html.writeAttribute(QStringLiteral("name"), QStringLiteral("viewport"));
    html.writeAttribute(QStringLiteral("content"), QStringLiteral("width=device-width, initial-scale=1"));
    html.writeTextElement(QStringLiteral("title"), tr("%1 — Review Sheet").arg(title));
    html.writeTextElement(QStringLiteral("style"), QStringLiteral(
        "body{margin:2rem auto;padding:0 1rem;max-width:54rem;background:#fff;color:#181b20;"
        "font:1rem/1.5 system-ui,sans-serif;overflow-wrap:anywhere}"
        "header{border-bottom:2px solid #40536b}"
        "section{margin:2rem 0}article{border:1px solid #a5aeb9;border-radius:.4rem;padding:1rem;margin:.75rem 0;"
        "break-inside:avoid}h1,h2,h3{line-height:1.2;margin:.4rem 0}h1,h2,h3,dt,dd{white-space:pre-wrap}"
        "p{margin:.4rem 0}header p{white-space:pre-wrap}dt{font-weight:600;margin-top:.6rem}dd{margin:0}"
        "@media print{body{max-width:none;margin:0}article{border-color:#777}}"));
    html.writeEndElement(); // head

    html.writeStartElement(QStringLiteral("body"));
    html.writeStartElement(QStringLiteral("header"));
    html.writeTextElement(QStringLiteral("p"), tr("Storyboard Review Sheet"));
    authoredText(html, QStringLiteral("h1"), title);
    if (!project.subtitle.isEmpty())
        authoredText(html, QStringLiteral("p"), project.subtitle);
    html.writeTextElement(QStringLiteral("p"), tr("%1 · %2 · %3 fps")
        .arg(scope, rangeSummary(project, spans, range),
             QString::number(project.fps, 'g', QLocale::FloatingPointShortest)));
    html.writeEndElement(); // header

    QStringList captionKeys;
    for (QString const& field : project.captionFields)
        captionKeys.append(field.trimmed().toCaseFolded());

    int shot = -1;
    for (qsizetype i = range.first; i < range.end; ++i) {
        BoardSpan const& span = spans[i];
        int const sceneNumber = span.shot + 1;
        int const panelNumber = span.panel + 1;
        auto const& scene = project.shots[span.shot];
        auto const& panel = scene.panels[span.panel];
        if (span.shot != shot) {
            if (shot >= 0)
                html.writeEndElement();
            shot = span.shot;
            html.writeStartElement(QStringLiteral("section"));
            html.writeAttribute(QStringLiteral("id"), QStringLiteral("scene-%1").arg(sceneNumber));
            authoredText(html, QStringLiteral("h2"), tr("Scene %1 — %2").arg(QString::number(sceneNumber), scene.name));
        }
        qint64 const first = firstFrame(project, span);
        qint64 const last = lastFrame(project, span);
        html.writeStartElement(QStringLiteral("article"));
        html.writeAttribute(QStringLiteral("id"), QStringLiteral("scene-%1-panel-%2").arg(sceneNumber).arg(panelNumber));
        html.writeAttribute(QStringLiteral("data-scene-number"), QString::number(sceneNumber));
        html.writeAttribute(QStringLiteral("data-panel-number"), QString::number(panelNumber));
        html.writeAttribute(QStringLiteral("data-board-panel-number"), QString::number(i + 1));
        html.writeAttribute(QStringLiteral("data-first-frame"), QString::number(first));
        html.writeAttribute(QStringLiteral("data-last-frame"), QString::number(last));
        html.writeAttribute(QStringLiteral("data-frames"), QString::number(span.length));
        QString const heading = tr("Panel %1").arg(panelNumber);
        authoredText(html, QStringLiteral("h3"), panel.name.isEmpty() ? heading : tr("%1 — %2").arg(heading, panel.name));
        QString const duration = span.length == 1 ? tr("Duration: 1 frame") : tr("Duration: %1 frames").arg(span.length);
        html.writeTextElement(QStringLiteral("p"), tr("%1 · %2").arg(frameRange(first, last), duration));

        QHash<QString, QString> captions;
        for (auto const& caption : panel.captions)
            if (!caption.text.isEmpty())
                captions.insert(caption.field.trimmed().toCaseFolded(), caption.text);
        if (!captions.isEmpty()) {
            html.writeStartElement(QStringLiteral("dl"));
            for (qsizetype field = 0; field < project.captionFields.size(); ++field) {
                auto const found = captions.constFind(captionKeys[field]);
                if (found == captions.cend())
                    continue;
                authoredText(html, QStringLiteral("dt"), project.captionFields[field]);
                authoredText(html, QStringLiteral("dd"), found.value());
            }
            html.writeEndElement(); // dl
        }
        html.writeEndElement(); // article
    }
    html.writeEndElement(); // section
    html.writeEndElement(); // body
    html.writeEndElement(); // html
}

void warning(QWidget& owner, QString const& detail)
{
    QMessageBox message(QMessageBox::Warning, tr("Review Sheet Not Exported"), detail, QMessageBox::Ok, &owner);
    message.setTextFormat(Qt::PlainText);
    message.exec();
}

struct Destination {
    bool exists = false;
    QString canonicalPath;
    qint64 size = 0;
    QDateTime modified;
    QDateTime created;
    bool operator==(Destination const&) const = default;
};

std::optional<Destination> destination(QString const& path)
{
    QFileInfo const info(path);
    if (info.isSymLink() || info.isJunction() || (info.exists() && !info.isFile()))
        return {};
    if (!info.exists())
        return Destination{};
    return Destination{true, info.canonicalFilePath(), info.size(), info.lastModified(), info.birthTime()};
}
}

void BoardExport::reviewSheet(QMainWindow& owner, BoardDocument const& document, int shot, int panel)
{
    BoardProject const project = document.project();
    QVector<BoardSpan> const spans = project.spans();
    if (spans.isEmpty())
        return;

    QString const projectPath = document.path();
    QString const packPath = document.packPath();
    bool changed = false;
    QDialog chooser(&owner);
    chooser.setObjectName(QStringLiteral("BoardReviewSheetOptions"));
    chooser.setWindowTitle(tr("Export Review Sheet"));
    auto const noticeChange = [&] { changed = true; };
    QObject::connect(&document, &BoardDocument::projectAboutToReset, &chooser, noticeChange);
    QObject::connect(&document, &BoardDocument::projectChanged, &chooser, noticeChange);
    auto const sameProject = [&] {
        if (!changed && document.path() == projectPath && document.packPath() == packPath)
            return true;
        owner.statusBar()->showMessage(tr("Review Sheet not exported. The storyboard changed; open Export Review Sheet again."), 6000);
        return false;
    };

    auto* const layout = new QVBoxLayout(&chooser);
    auto* const instructions = new QLabel(tr("Export committed captions and frame ranges to an offline HTML file, without artwork or audio. "
                                              "Scene and panel scopes use the selection when this dialog opens."), &chooser);
    instructions->setWordWrap(true);
    instructions->setTextFormat(Qt::PlainText);
    layout->addWidget(instructions);
    auto* const label = new QLabel(tr("Scope"), &chooser);
    auto* const scopes = new QComboBox(&chooser);
    scopes->setObjectName(QStringLiteral("BoardReviewScope"));
    label->setBuddy(scopes);
    layout->addWidget(label);
    layout->addWidget(scopes);
    QVector<Range> ranges{{0, spans.size()}};
    scopes->addItem(tr("Entire Storyboard"));
    for (qsizetype i = 0; i < spans.size(); ++i) {
        if (spans[i].shot != shot || spans[i].panel != panel)
            continue;
        qsizetype first = i;
        qsizetype end = i + 1;
        while (first > 0 && spans[first - 1].shot == shot)
            --first;
        while (end < spans.size() && spans[end].shot == shot)
            ++end;
        ranges.append({first, end});
        scopes->addItem(tr("Selected Scene (Scene %1)").arg(shot + 1));
        ranges.append({i, i + 1});
        scopes->addItem(tr("Selected Panel (Scene %1, Panel %2)").arg(shot + 1).arg(panel + 1));
        break;
    }
    auto* const summary = new QLabel(&chooser);
    summary->setObjectName(QStringLiteral("BoardReviewRange"));
    summary->setTextFormat(Qt::PlainText);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto const updateRange = [&](int row) {
        if (row >= 0 && row < ranges.size())
            summary->setText(rangeSummary(project, spans, ranges[row]));
    };
    QObject::connect(scopes, &QComboBox::currentIndexChanged, &chooser, updateRange);
    updateRange(scopes->currentIndex());

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &chooser);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Next"));
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &chooser, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &chooser, &QDialog::reject);
    scopes->setFocus();
    if (chooser.exec() != QDialog::Accepted || !sameProject())
        return;
    int const row = scopes->currentIndex();
    if (row < 0 || row >= ranges.size())
        return;
    Range const range = ranges[row];
    QString const scope = scopes->itemText(row);

    QDir const directory = QFileInfo(packPath.isEmpty() ? projectPath : packPath).dir();
    QFileDialog save(&owner, tr("Save Review Sheet"), directory.absolutePath(), tr("Review Sheet (*.html)"));
    save.setAcceptMode(QFileDialog::AcceptSave);
    save.setFileMode(QFileDialog::AnyFile);
    save.setOption(QFileDialog::DontConfirmOverwrite);
    save.setDefaultSuffix(QStringLiteral("html"));
    save.selectFile(project.name + QStringLiteral(" - ") + tr("Review Sheet") + QStringLiteral(".html"));
    if (save.exec() != QDialog::Accepted || !sameProject())
        return;
    QString const path = save.selectedFiles().value(0);
    if (path.isEmpty())
        return;
    QFileInfo const output(path);
    if (output.suffix().compare(QLatin1String("html"), Qt::CaseInsensitive) != 0
#ifdef Q_OS_WIN
        || output.fileName().contains(u':')
#endif
    ) {
        warning(owner, tr("Choose a filename ending in .html."));
        return;
    }
    auto const original = destination(path);
    if (!original) {
        warning(owner, tr("Choose a regular HTML file, not a folder or link."));
        return;
    }
    if (original->exists) {
        QMessageBox replace(QMessageBox::Question, tr("Replace Review Sheet"),
                            tr("Replace the existing file “%1”?").arg(output.fileName()),
                            QMessageBox::Yes | QMessageBox::Cancel, &owner);
        replace.setTextFormat(Qt::PlainText);
        replace.setDefaultButton(QMessageBox::Cancel);
        replace.setEscapeButton(QMessageBox::Cancel);
        replace.button(QMessageBox::Yes)->setText(tr("Replace"));
        if (replace.exec() != QMessageBox::Yes || !sameProject())
            return;
    }
    QString const destinationChanged = tr("The destination changed. Choose the file again before replacing it.");
    if (destination(path) != original) {
        warning(owner, destinationChanged);
        return;
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        warning(owner, file.errorString());
        return;
    }
    QXmlStreamWriter html(&file);
    writeSheet(html, project, spans, range, scope);
    if (html.hasError() || file.error() != QFileDevice::NoError) {
        QString const error = file.error() != QFileDevice::NoError ? file.errorString()
            : tr("Some storyboard text could not be written as HTML.");
        file.cancelWriting();
        warning(owner, error);
        return;
    }
    if (destination(path) != original) {
        file.cancelWriting();
        warning(owner, destinationChanged);
        return;
    }
    if (!file.commit()) {
        warning(owner, file.errorString());
        return;
    }
    owner.statusBar()->showMessage(tr("Review Sheet exported to %1").arg(QDir::toNativeSeparators(path)), 6000);
}
