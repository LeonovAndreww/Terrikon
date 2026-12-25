// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QLineEdit>
#include "qt.hpp"

struct SearchLineEdit : QLineEdit
{
    explicit SearchLineEdit(QWidget *parent = nullptr) : QLineEdit(parent) { setPlaceholderText(qtr("Search")); }
};
