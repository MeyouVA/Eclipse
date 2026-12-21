// Eclipse - an independent, silent preview of checked Storyboard review rows.
#pragma once

#include <functional>

class BoardDocument;
class BoardPlayback;
class QAbstractItemModel;
class QDialog;
class QModelIndex;
class QWidget;

namespace board_review_playback {
void show(QDialog& parent, QWidget& source, QAbstractItemModel& rows, BoardDocument const& document,
          BoardPlayback const& mainTransport, std::function<int(QModelIndex const&)> const& sourceRow,
          std::function<bool()> const& current);
}
