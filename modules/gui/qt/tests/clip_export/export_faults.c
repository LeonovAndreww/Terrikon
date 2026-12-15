/*****************************************************************************
 * Regression tests for clip export failures.
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

/* Linux fixture: exercise only the private export directory. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef ssize_t (*write_fn)(int, const void *, size_t);
typedef int (*link_fn)(const char *, const char *);

static int within_case(const char *path) {
    const char *root = getenv("CLIP_TEST_ROOT");
    if (!path || !root || !*root || *root != '/')
        return 0;
    size_t n = strlen(root);
    return strncmp(path, root, n) == 0 && path[n] == '/';
}

static void log_phase(const char *phase, write_fn real_write) {
    const char *root = getenv("CLIP_TEST_ROOT");
    char marker[PATH_MAX];
    if (snprintf(marker, sizeof(marker), "%s/%s", root, phase) >= (int)sizeof(marker))
        return;
    int out = open(marker, O_CREAT|O_WRONLY|O_CLOEXEC|O_NOFOLLOW|O_EXCL, 0600);
    if (out >= 0) {
        (void)real_write(out, phase, strlen(phase));
        close(out);
    }
}

__attribute__((visibility("default")))
ssize_t write(int fd, const void *data, size_t size) {
    write_fn real_write = (write_fn)dlsym(RTLD_NEXT, "write");
    const char *mode = getenv("CLIP_TEST_MODE");
    if (mode && strcmp(mode,"full") == 0 && size) {
        char proc[48], dest[PATH_MAX];
        snprintf(proc,sizeof(proc),"/proc/self/fd/%d",fd);
        ssize_t len = readlink(proc,dest,sizeof(dest)-1);
        if (len > 0) {
            dest[len] = '\0';
            struct stat st;
            if (within_case(dest) && strstr(dest,"/.terrikon-clip-")
                && fstat(fd,&st) == 0 && st.st_size > 0) {
                const int full = open("/dev/full",O_WRONLY|O_CLOEXEC);
                if (full >= 0) {
                    ssize_t ret = real_write(full,data,size);
                    int e = errno;
                    close(full);
                    if (ret == -1 && e == ENOSPC) {
                        log_phase("write-enospc",real_write);
                        errno = e;
                        return ret;
                    }
                }
            }
        }
    }
    return real_write(fd,data,size);
}

__attribute__((visibility("default")))
int link(const char *from, const char *to) {
    link_fn real_link = (link_fn)dlsym(RTLD_NEXT,"link");
    const char *mode = getenv("CLIP_TEST_MODE");
    if (mode && strcmp(mode,"publish") == 0 && within_case(from) && within_case(to)
        && strstr(from,"/.terrikon-clip-")) {
        struct stat st;
        if (lstat(to,&st) == 0)
            return real_link(from,to);
        log_phase("publish-eacces",(write_fn)dlsym(RTLD_NEXT,"write"));
        errno = EACCES;
        return -1;
    }
    return real_link(from,to);
}
