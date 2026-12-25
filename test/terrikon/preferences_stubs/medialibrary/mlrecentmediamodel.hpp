// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "maininterface/mainctx.hpp"

#include <vlc_media_library.h>

struct MLRecentMediaModel : QObject
{
    using QObject::QObject;
    void setMl(MediaLib *) {}
    void clearHistory() {}
};
