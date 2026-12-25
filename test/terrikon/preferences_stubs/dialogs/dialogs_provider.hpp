// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QObject>

class DialogsProvider : public QObject
{
public:
    static DialogsProvider *getInstance() { static DialogsProvider provider; return &provider; }
    void showToolbarEditorDialog() {}
    void messagesDialog(int) {}
};
