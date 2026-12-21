#pragma once

#include <QString>
#include <functional>

class BoardDocument;
class QMainWindow;
class QWidget;
struct BoardProject;
namespace StoryboardPdf { struct Profile; }

namespace BoardExport {
using Progress = std::function<bool(int frame)>;
bool pdf(BoardProject const& project, QString const& projectFile, QString const& path,
         StoryboardPdf::Profile const& profile, QString* error);
bool movie(BoardProject const& project, QString const& projectFile, QString const& path, bool transparent,
           Progress const& progress, QString* error);
bool images(BoardProject const& project, QString const& folder, bool transparent, Progress const& progress, QString* error);
bool animation(BoardProject const& project, QString const& projectFile, QString const& folder, QString* error);
void selectedAnimationScene(QMainWindow& owner, BoardDocument const& document, int shot,
                            std::function<bool()> const& canExport);
void selectedAnimationRange(QMainWindow& owner, BoardDocument const& document, int currentShot,
                            std::function<bool()> const& canExport);
void pictureRange(QMainWindow& owner, QWidget& host, BoardDocument const& document, int shot, int panel,
                  std::function<QString()> const& block);
void editableCut(QMainWindow& owner, QWidget& host, BoardDocument const& document, int shot, int panel,
                 std::function<QString()> const& block);
void reviewSheet(QMainWindow& owner, BoardDocument const& document, int shot, int panel,
                 std::function<QString()> const& illustratedBlock = {}, QWidget* host = nullptr);
}
