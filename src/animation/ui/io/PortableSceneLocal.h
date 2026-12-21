// Eclipse - portable scene staging with its existing private folder prefix.
#pragma once

#include "platform/LocalFolderStagingWindows.h"

namespace portable_scene::local {

using namespace local_files_windows;

class Staging final : public StagedFolder {
public:
    explicit Staging(Handle const& parent) : StagedFolder(parent, QStringLiteral(".eclipse-portable-")) {}
};

} // namespace portable_scene::local
