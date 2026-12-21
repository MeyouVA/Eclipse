#pragma once

#include <QString>

struct BoardProject;

namespace BoardExport::AnimationScenes {
bool hasIncomingDissolve(BoardProject const& project, int shot);
BoardProject isolate(BoardProject const& source, int shot, int begin, int end);
bool writeFolder(BoardProject const& project, QString const& projectFile, QString const& folder,
                 bool requireLocalSound, QString* error);
}
