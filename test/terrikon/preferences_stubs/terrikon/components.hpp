// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QObject>

namespace terrikon
{
struct Components : QObject
{
    Q_OBJECT
public:
    static Components *instance() { return nullptr; }
    bool installed(const QString &) const { return false; }
    QString version(const QString &) const { return {}; }
    void showDialog() {}
signals:
    void changed(const QString &id);
};
}
