/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../modules/access/file_recovery.h"

#include <assert.h>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    assert(argc == 2 && chdir(argv[1]) == 0);
    int first = open("clip", O_RDONLY | O_CREAT, 0600);
    assert(first >= 0);

    struct file_identity identity;
    assert(file_identity_Get(first, &identity));
    int same = open("clip", O_RDONLY);
    assert(same >= 0 && file_identity_Matches(&identity, same));
    close(same);
    close(first);

    assert(rename("clip", "previous") == 0);
    int replacement = open("clip", O_RDONLY | O_CREAT, 0600);
    assert(replacement >= 0 && lseek(replacement, 0, SEEK_SET) == 0);
    assert(!file_identity_Matches(&identity, replacement));
    close(replacement);

    assert(file_error_CanRetry(EIO));
    assert(!file_error_CanRetry(EINTR));
    assert(!file_error_CanRetry(EACCES));
    assert(!file_error_CanRetry(EBADF));
    return 0;
}
