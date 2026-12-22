/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <QtQml/qqmlregistration.h>
#include <QPointer>
#include <QUrl>

#define qtu(value) (value).toUtf8().constData()
inline QString urlToDisplayString(const QUrl &url) { return url.toDisplayString(); }
