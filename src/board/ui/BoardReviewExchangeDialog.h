#pragma once

#include "board/model/BoardContent.h"

#include <functional>

class BoardDocument;
class QDialog;
class QToolButton;

namespace BoardReviewExchangeDialog {
void attach(QToolButton& button, QDialog& review, BoardDocument& document, std::function<QString()> blocked,
            std::function<QString(BoardPanel::ReviewStatus)> statusName, std::function<void(QString const&, bool)> report);
}
