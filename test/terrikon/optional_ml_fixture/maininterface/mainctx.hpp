/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <QObject>

class MediaLib;
class MainCtx : public QObject
{
    Q_OBJECT
public:
    explicit MainCtx(MediaLib *library = nullptr) : library(library) {}
    MediaLib *getMediaLibrary() const { return library; }
private:
    MediaLib *library;
};
