/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../src/win32/terrikon_ipc.h"

#include <assert.h>
#include <unistd.h>

static const char *next(const char **pos)
{
    size_t length;
    memcpy(&length, *pos, sizeof(length));
    *pos += sizeof(length);
    const char *value = *pos;
    assert(strlen(value) + 1 == length);
    *pos += length;
    return value;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    assert(chdir(argv[1]) == 0);
    char *expected = vlc_path2uri("same clip.ogg", NULL);
    assert(expected != NULL);

    const char *const media[] = { "same clip.ogg", ":start-time=7", "file:///other.ogg" };
    size_t size = 0;
    vlc_ipc_data_t *handoff = terrikon_IpcArguments(3, media, true, &size);
    assert(handoff != NULL);
    assert(handoff->argc == 3 && handoff->enqueue);

    // Reading the handoff from a different directory must not change its URI.
    assert(chdir(argv[2]) == 0);
    char *wrong_file = vlc_path2uri("same clip.ogg", NULL);
    assert(wrong_file != NULL && strcmp(expected, wrong_file) != 0);
    const char *pos = handoff->data;
    assert(strcmp(next(&pos), expected) == 0);
    assert(strcmp(next(&pos), ":start-time=7") == 0);
    assert(strcmp(next(&pos), "file:///other.ogg") == 0);
    assert(pos == (const char *)handoff + size);
    free(wrong_file);
    free(expected);
    free(handoff);

    handoff = terrikon_IpcArguments(0, NULL, false, &size);
    assert(handoff != NULL && handoff->argc == 0 && size == sizeof(*handoff));
    free(handoff);
    return 0;
}
