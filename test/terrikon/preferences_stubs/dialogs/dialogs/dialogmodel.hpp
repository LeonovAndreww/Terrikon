// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QString>

struct DialogErrorModel
{
    static DialogErrorModel *getInstance() { static DialogErrorModel model; return &model; }
    void pushError(const QString &, const QString &) {}
};
