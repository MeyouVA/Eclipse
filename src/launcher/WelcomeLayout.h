#pragma once

#include <QHBoxLayout>
#include <QString>
#include <QVBoxLayout>
#include <QWidget>

namespace WelcomeLayout {
inline void addCards(QVBoxLayout* outer, QWidget* page, QWidget* create, QWidget* recent, char const* name)
{
    auto* content = new QWidget(page);
    content->setObjectName(QLatin1String(name));
    content->setMaximumWidth(1040);
    auto* cards = new QHBoxLayout(content);
    cards->setContentsMargins(0, 0, 0, 0);
    cards->setSpacing(16);
    // Two cards of one height, each drawn with its edge (EclipseStyle).
    create->setProperty("card", true);
    recent->setProperty("card", true);
    cards->addWidget(create, 2);
    cards->addWidget(recent, 1);

    auto* centered = new QHBoxLayout;
    centered->setContentsMargins(12, 14, 12, 12);
    centered->addStretch(1);
    centered->addWidget(content, 16);
    centered->addStretch(1);
    outer->addLayout(centered);
    outer->addStretch(1);
}
}
