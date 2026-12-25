// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QTableWidget>
#include <QUrl>

class MainCtx;

struct MLFoldersModel : QObject
{
    using QObject::QObject;
    void setCtx(MainCtx *) {}
};
using MLBannedFoldersModel = MLFoldersModel;

struct MLFoldersEditor : QTableWidget
{
    using QTableWidget::QTableWidget;
    void setMLFoldersModel(MLFoldersModel *) {}
    void add(const QUrl &) {}
    void commit() {}
};
