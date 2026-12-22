/*****************************************************************************
 * Copyright (C) 2026 Terrikon contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *****************************************************************************/

#ifndef TERRIKON_QUEUE_SNAPSHOT_HPP
#define TERRIKON_QUEUE_SNAPSHOT_HPP

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <QString>
#include <vlc_common.h>
#include <vlc_playlist.h>

namespace recovery
{
int saveQueue(vlc_playlist_t *, const QString &fileName, const QString &snapshot);
bool restoreQueue(vlc_object_t *, vlc_playlist_t *,
                  const QString &path, const QString &snapshot);
}

#endif
