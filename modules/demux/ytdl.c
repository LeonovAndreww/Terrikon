/*****************************************************************************
 * ytdl.c:
 *****************************************************************************
 * Copyright (C) 2019-2020 Rémi Denis-Courmont
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef _WIN32
# include <winsock2.h>
# include <windows.h>
# include <fcntl.h>
#else
# include <fcntl.h>
# include <poll.h>
#endif

#include "json/json.h"
#include <vlc_common.h>
#include <vlc_configuration.h>
#include <vlc_demux.h>
#include <vlc_access.h>
#include <vlc_stream.h>
#include <vlc_fs.h>
#include <vlc_input_item.h>
#include <vlc_plugin.h>
#include <vlc_spawn.h>
#include <vlc_strings.h>
#include <vlc_interrupt.h>
#include <vlc_rand.h>
#include <vlc_url.h>
#include <vlc_charset.h>
#include <sys/stat.h>

/* Keep the address off the command line, and bound the entire exchange,
 * including writing the address when the extractor has not started reading. */
#define YTDL_TIMEOUT VLC_TICK_FROM_SEC(30)
#define YTDL_MAX_URL 32768

struct ytdl_json {
    struct vlc_logger *logger;
    int fd;
    vlc_tick_t deadline;
    bool failed;
};

static int remaining_ms(vlc_tick_t deadline)
{
    vlc_tick_t left = deadline - vlc_tick_now();
    if (vlc_killed() || left <= 0)
        return 0;
    return (int)((left + VLC_TICK_FROM_MS(1) - 1) / VLC_TICK_FROM_MS(1));
}

#ifdef _WIN32
/* The child gets an ordinary synchronous standard handle; only the
 * parent end is overlapped. CRT read/write on an overlapped standard
 * handle is not portable across extractor builds. */
static int ytdl_pipe(int fds[2], bool parent_reads)
{
    uint64_t random;
    vlc_rand_bytes(&random, sizeof(random));
    wchar_t name[96];
    swprintf(name, ARRAY_SIZE(name), L"\\\\.\\pipe\\Terrikon-ytdl-%lu-%016llx",
             (unsigned long)GetCurrentProcessId(), (unsigned long long)random);
    // As with CreatePipe, the server is always the read end. Closing
    // the writer delivers EOF after the buffered bytes have been read.
    HANDLE reader = CreateNamedPipeW(name, PIPE_ACCESS_INBOUND
        | (parent_reads ? FILE_FLAG_OVERLAPPED : 0) | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 4096, 4096, 0, NULL);
    if (reader == INVALID_HANDLE_VALUE) {
        errno = EIO;
        return -1;
    }
    HANDLE writer = CreateFileW(name, GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                                parent_reads ? 0 : FILE_FLAG_OVERLAPPED, NULL);
    if (writer == INVALID_HANDLE_VALUE) {
        CloseHandle(reader);
        errno = EIO;
        return -1;
    }
    HANDLE parent = parent_reads ? reader : writer;
    HANDLE child = parent_reads ? writer : reader;
    int p = _open_osfhandle((intptr_t)parent,
        (parent_reads ? _O_RDONLY : _O_WRONLY) | _O_BINARY | _O_NOINHERIT);
    if (p < 0) {
        CloseHandle(parent);
        CloseHandle(child);
        return -1;
    }
    int c = _open_osfhandle((intptr_t)child,
        (parent_reads ? _O_WRONLY : _O_RDONLY) | _O_BINARY | _O_NOINHERIT);
    if (c < 0) {
        vlc_close(p);
        CloseHandle(child);
        return -1;
    }
    fds[parent_reads ? 0 : 1] = p;
    fds[parent_reads ? 1 : 0] = c;
    return 0;
}

static ssize_t pipe_io(int fd, void *buf, size_t size, bool writing,
                       vlc_tick_t deadline)
{
    if (!remaining_ms(deadline))
        return -1;
    HANDLE handle = (HANDLE)_get_osfhandle(fd);
    OVERLAPPED ov = {0};
    ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!ov.hEvent)
        return -1;
    DWORD count = 0;
    DWORD length = (DWORD)__MIN(size, (size_t)UINT32_MAX);
    BOOL ok = writing ? WriteFile(handle, buf, length, &count, &ov)
                      : ReadFile(handle, buf, length, &count, &ov);
    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    bool cancelled = false;
    if (!ok && error == ERROR_IO_PENDING) {
        while (WaitForSingleObject(ov.hEvent, 0) == WAIT_TIMEOUT) {
            int left = remaining_ms(deadline);
            if (!left || vlc_msleep_i11e(VLC_TICK_FROM_MS(__MIN(left, 20)))) {
                cancelled = true;
                // Cancel only our operation and wait for its completion
                // before the OVERLAPPED and buffer leave scope.
                CancelIo(handle);
                break;
            }
        }
        ok = GetOverlappedResult(handle, &ov, &count, TRUE);
        error = ok ? ERROR_SUCCESS : GetLastError();
    }
    CloseHandle(ov.hEvent);
    if (cancelled || vlc_killed())
        return -1;
    if (ok)
        return count;
    if (!writing && (error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF))
        return 0;
    return -1;
}
#else
static int ytdl_pipe(int fds[2], bool parent_reads)
{
    if (vlc_pipe(fds))
        return -1;
    int fd = fds[parent_reads ? 0 : 1];
    int flags = fcntl(fd, F_GETFL);
    if (flags != -1 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) != -1)
        return 0;
    vlc_close(fds[0]);
    vlc_close(fds[1]);
    return -1;
}

static ssize_t pipe_io(int fd, void *buf, size_t size, bool writing,
                       vlc_tick_t deadline)
{
    for (;;) {
        int left = remaining_ms(deadline);
        if (!left)
            return -1;
        struct pollfd pollfd = { .fd = fd, .events = writing ? POLLOUT : POLLIN };
        if (vlc_poll_i11e(&pollfd, 1, left) <= 0)
            return -1;
        ssize_t val = writing ? vlc_write(fd, buf, size) : read(fd, buf, size);
        if (val >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK))
            return val;
    }
}
#endif

void json_parse_error(void *data, const char *msg)
{
    struct ytdl_json *sys = data;
    if (!sys->failed && !vlc_killed())
        vlc_error(sys->logger, "%s", msg);
}

size_t json_read(void *data, void *buf, size_t size)
{
    struct ytdl_json *sys = data;
    if (sys->failed)
        return 0;
    ssize_t val = pipe_io(sys->fd, buf, size, false, sys->deadline);
    if (val < 0) {
        sys->failed = true;
        return 0;
    }
    return val;
}

struct ytdl_process {
    pid_t pid;
#ifdef _WIN32
    HANDLE handle;
#endif
};

static void ytdl_reap(struct ytdl_process *child)
{
#ifdef _WIN32
    if (child->handle) {
        if (WaitForSingleObject(child->handle, 0) == WAIT_TIMEOUT) {
            TerminateProcess(child->handle, 1);
            WaitForSingleObject(child->handle, 1000);
        }
        CloseHandle(child->handle);
    }
#else
    // Reap even when the extractor ignores SIGTERM. The PID cannot be
    // reused until we collect this child.
    kill(child->pid, SIGKILL);
    vlc_waitpid(child->pid);
#endif
}

static int ytdl_popen(struct ytdl_process *child, const char *argv[],
                      const char *address, vlc_tick_t deadline)
{
    size_t length = strlen(address);
    if (length == 0 || length > YTDL_MAX_URL || strpbrk(address, "\r\n")) {
        errno = EINVAL;
        return -1;
    }
    int input[2], output[2];
    if (ytdl_pipe(input, false))
        return -1;
    if (ytdl_pipe(output, true)) {
        vlc_close(input[0]);
        vlc_close(input[1]);
        return -1;
    }
    int fdv[] = { input[0], output[1], -1, -1 };
    int val = vlc_spawnp(&child->pid, argv[0], fdv, argv);
    vlc_close(input[0]);
    vlc_close(output[1]);
    if (val) {
        vlc_close(input[1]);
        vlc_close(output[0]);
        errno = val;
        return -1;
    }
#ifdef _WIN32
    child->handle = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, child->pid);
#endif
    char *line = malloc(length + 1);
    size_t written = 0;
    if (line) {
        memcpy(line, address, length);
        line[length] = '\n';
        while (written < length + 1) {
            ssize_t n = pipe_io(input[1], line + written, length + 1 - written,
                                true, deadline);
            if (n <= 0)
                break;
            written += n;
        }
        free(line);
    }
    vlc_close(input[1]);
    if (written != length + 1) {
        vlc_close(output[0]);
        ytdl_reap(child);
        errno = EINTR;
        return -1;
    }
    return output[0];
}

struct ytdl_playlist {
    struct json_object json;
    stream_t *source;
    struct {
        es_out_t out;
        es_out_t *target;
        const char *lang;
    } esout;
};

static bool FormatHasManifest(const struct json_object *fmt)
{
    const char *protocol = json_get_str(fmt, "protocol");

    if (protocol == NULL || json_get_str(fmt, "manifest_url") == NULL)
        return false;

    return strncmp(protocol, "m3u8", 4) == 0 /* HLS */
        || strcmp(protocol, "http_dash_segments") == 0 /* DASH */
        || strcmp(protocol, "ism") == 0; /* Smooth Streaming */
}

static const char *FormatURL(const struct json_object *fmt)
{
    if (FormatHasManifest(fmt))
        return json_get_str(fmt, "manifest_url");

    return json_get_str(fmt, "url");
}

/* yt-dlp sets the codec to "none" when a format has no such track.
 * Treat unknown as a present track. */
static bool FormatHasTrack(const struct json_object *fmt, const char *codec)
{
    const char *str = json_get_str(fmt, codec);

    return str == NULL || strcmp(str, "none") != 0;
}

/* Prefer the highest resolution not above the preferred one, or else
 * the lowest resolution (or the highest if there is no preference). */
static int CompareHeight(double h_a, double h_b, double pref_height)
{
    if (isnan(h_a) != isnan(h_b))
        return isnan(h_a) ? -1 : +1;
    if (isnan(pref_height)) {
        if (isgreater(h_a, h_b))
            return +1;
        if (isless(h_a, h_b))
            return -1;
    } else if (islessequal(h_a, pref_height)) {
        if (!islessequal(h_b, pref_height))
            return +1;
        if (h_a > h_b)
            return +1;
        if (h_a < h_b)
            return -1;
    } else {
        if (islessequal(h_b, pref_height))
            return -1;
        if (isless(h_a, h_b))
            return +1;
        if (isgreater(h_a, h_b))
            return -1;
    }

    return 0;
}

/* What is played if a format is picked */
struct ytdl_tracks {
    bool manifest;
    bool audio;
    bool video;
    double lang;
    double height;
    double abr;
};

static void AddFormatTracks(struct ytdl_tracks *t,
                            const struct json_object *fmt, double pref_height)
{
    double lang = json_get_num(fmt, "language_preference");
    double abr = json_get_num(fmt, "abr");

    if (FormatHasTrack(fmt, "acodec"))
        t->audio = true;

    if (FormatHasTrack(fmt, "vcodec")) {
        double height = json_get_num(fmt, "height");
        const double width = json_get_num(fmt, "width");
        // yt-dlp's res selector uses the shorter edge (including Shorts).
        if (isgreater(width, 0.))
            height = isgreater(height, 0.) ? fmin(height, width) : width;

        if (isnan(t->height) || CompareHeight(height, t->height,
                                              pref_height) > 0)
            t->height = height;
        t->video = true;
    }

    if (isnan(t->lang) || isgreater(lang, t->lang))
        t->lang = lang;
    if (isnan(t->abr) || isgreater(abr, t->abr))
        t->abr = abr;
}

static void GetFormatTracks(struct ytdl_tracks *t,
                            const struct json_array *fmts,
                            const struct json_object *fmt, double pref_height)
{
    t->manifest = FormatHasManifest(fmt);
    t->audio = t->video = false;
    t->lang = t->height = t->abr = NAN;

    if (!t->manifest) {
        AddFormatTracks(t, fmt, pref_height);
        return;
    }

    /* The manifest provides all the formats that it lists, not only the
     * variant described by this format. */
    const char *url = json_get_str(fmt, "manifest_url");

    for (size_t i = 0; i < fmts->size; i++) {
        const struct json_value *v = &fmts->entries[i];

        if (v->type == JSON_OBJECT && FormatHasManifest(&v->object)
         && strcmp(json_get_str(&v->object, "manifest_url"), url) == 0)
            AddFormatTracks(t, &v->object, pref_height);
    }
}

static int CompareTracks(const struct ytdl_tracks *a,
                         const struct ytdl_tracks *b, double pref_height)
{
    /* Never choose an audio-only format instead of available video.
     * Among video formats prefer one with audio. Audio-only sources
     * still select audio and its best bitrate/language. */
    if (a->video != b->video)
        return a->video ? +1 : -1;
    if (a->audio != b->audio)
        return a->audio ? +1 : -1;

    /* Prefer the original audio language over dubs */
    if (isgreater(a->lang, b->lang))
        return +1;
    if (isgreater(b->lang, a->lang))
        return -1;

    int val = CompareHeight(a->height, b->height, pref_height);
    if (val != 0)
        return val;

    /* Prefer formats with manifests */
    if (a->manifest != b->manifest)
        return a->manifest ? +1 : -1;

    if (isgreater(a->abr, b->abr))
        return +1;
    if (isgreater(b->abr, a->abr))
        return -1;

    return 0;
}

static const struct json_object *PickFormat(stream_t *s,
                                            const struct json_object *entry)
{
     const struct json_value *fmts = json_get(entry, "formats");

     if (fmts == NULL)
         return entry; /* only one format */
     if (fmts->type != JSON_ARRAY)
         return NULL;

     const struct json_object *best_fmt = NULL;
     struct ytdl_tracks best = { 0 };
     double pref_height = var_InheritInteger(s, "preferred-resolution");

     if (isless(pref_height, 0.))
         pref_height = NAN;

     for (size_t i = 0; i < fmts->array.size; i++) {
         const struct json_value *v = &fmts->array.entries[i];

         if (v->type != JSON_OBJECT)
             continue;

         const struct json_object *fmt = &v->object;
         struct ytdl_tracks tracks;

         GetFormatTracks(&tracks, &fmts->array, fmt, pref_height);

         /* On a tie, prefer the later format as yt-dlp sorts them from worst
          * to best. */
         if (best_fmt == NULL
          || CompareTracks(&tracks, &best, pref_height) >= 0) {
             best_fmt = fmt;
             best = tracks;
         }
     }

     return best_fmt;
}

static void SetHTTPHeader(vlc_object_t *obj, const struct json_object *headers,
                          const char *name, const char *varname)
{
    const char *value = json_get_str(headers, name);

    if (value != NULL && strlen(value) <= 8192 && !strpbrk(value, "\r\n")) {
        var_Create(obj, varname, VLC_VAR_STRING);
        var_SetString(obj, varname, value);
    }
}

/* Use the same HTTP headers as yt-dlp, as some servers reject requests
 * with another User-Agent or without a Referer. */
static void SetHTTPHeaders(vlc_object_t *obj, const struct json_object *fmt)
{
    const struct json_object *headers = json_get_object(fmt, "http_headers");

    if (headers == NULL)
        return;

    SetHTTPHeader(obj, headers, "User-Agent", "http-user-agent");
    SetHTTPHeader(obj, headers, "Referer", "http-referrer");
}

static void AddHTTPOption(input_item_t *item, const struct json_object *headers,
                          const char *name, const char *varname)
{
    const char *value = json_get_str(headers, name);
    char *option;

    if (value != NULL && asprintf(&option, "%s=%s", varname, value) != -1) {
        input_item_AddOption(item, option, VLC_INPUT_OPTION_UNIQUE);
        free(option);
    }
}

static void AddHTTPOptions(input_item_t *item, const struct json_object *fmt)
{
    const struct json_object *headers = json_get_object(fmt, "http_headers");

    if (headers == NULL)
        return;

    AddHTTPOption(item, headers, "User-Agent", "http-user-agent");
    AddHTTPOption(item, headers, "Referer", "http-referrer");
}

static bool LanguageMatch(const char *a, const char *b)
{
    size_t len = strcspn(a, "-_");

    return len > 0 && strcspn(b, "-_") == len
        && vlc_ascii_strncasecmp(a, b, len) == 0;
}

static es_out_id_t *EsOutAdd(es_out_t *out, input_source_t *in,
                             const es_format_t *fmt)
{
    struct ytdl_playlist *sys = container_of(out, struct ytdl_playlist,
                                             esout.out);
    es_out_t *target = sys->esout.target;

    if (sys->esout.lang != NULL && fmt->i_cat == AUDIO_ES
     && fmt->i_priority == ES_PRIORITY_SELECTABLE_MIN
     && fmt->psz_language != NULL
     && LanguageMatch(fmt->psz_language, sys->esout.lang)) {
        es_format_t copy = *fmt;

        /* Prefer the tracks in the language selected by yt-dlp */
        copy.i_priority = ES_PRIORITY_SELECTABLE_MIN + 1;
        return target->cbs->add(target, in, &copy);
    }

    return target->cbs->add(target, in, fmt);
}

static int EsOutSend(es_out_t *out, es_out_id_t *id, block_t *block)
{
    struct ytdl_playlist *sys = container_of(out, struct ytdl_playlist,
                                             esout.out);
    es_out_t *target = sys->esout.target;

    return target->cbs->send(target, id, block);
}

static void EsOutDel(es_out_t *out, es_out_id_t *id)
{
    struct ytdl_playlist *sys = container_of(out, struct ytdl_playlist,
                                             esout.out);
    es_out_t *target = sys->esout.target;

    target->cbs->del(target, id);
}

static int EsOutControl(es_out_t *out, input_source_t *in, int query,
                        va_list args)
{
    struct ytdl_playlist *sys = container_of(out, struct ytdl_playlist,
                                             esout.out);
    es_out_t *target = sys->esout.target;

    return target->cbs->control(target, in, query, args);
}

static void EsOutDestroy(es_out_t *out)
{
    (void) out;
}

static const struct es_out_callbacks ytdl_esout_cbs = {
    .add = EsOutAdd,
    .send = EsOutSend,
    .del = EsOutDel,
    .control = EsOutControl,
    .destroy = EsOutDestroy,
};

static const char *PickArt(const struct json_object *entry)
{
    const struct json_value *v = json_get(entry, "thumbnails");

    if (v == NULL || v->type != JSON_ARRAY || v->array.size == 0)
        return NULL;

    v = &v->array.entries[0];

    if (v->type != JSON_OBJECT)
        return NULL;

    return json_get_str(&v->object, "url");
}

static void GetMeta(vlc_meta_t *meta, const struct json_object *json)
{
    const char *title = json_get_str(json, "title");
    if (title != NULL)
        vlc_meta_Set(meta, vlc_meta_Title, title);

    const char *desc = json_get_str(json, "description");
    if (desc != NULL)
        vlc_meta_Set(meta, vlc_meta_Description, desc);

    const char *author = json_get_str(json, "uploader");
    if (author != NULL)
        vlc_meta_Set(meta, vlc_meta_Artist, author);

    const char *arturl = PickArt(json);
    if (arturl != NULL)
        vlc_meta_Set(meta, vlc_meta_ArtworkURL, arturl);
}

static int ReadItem(stream_t *s, input_item_node_t *node,
                    const struct json_object *json)
{
    const struct json_object *fmt = PickFormat(s, json);

    if (fmt == NULL)
        return VLC_EGENERIC;

    const char *url = FormatURL(fmt);

    if (url == NULL)
        return VLC_EGENERIC;

    const char *title = json_get_str(json, "title");
    double duration = json_get_num(json, "duration");
    vlc_tick_t ticks = isnan(duration) ? INPUT_DURATION_UNSET
                                       : lround(duration * CLOCK_FREQ);
    char *wrapurl;

    if (title == NULL)
        title = url;
    if (unlikely(asprintf(&wrapurl, "ytdl://%s", url) == -1))
        return VLC_ENOMEM;

    input_item_t *item = input_item_NewStream(wrapurl, title, ticks);

    free(wrapurl);

    if (unlikely(item == NULL))
        return VLC_ENOMEM;

    /* Don't care to lock, the item is still private. */
    GetMeta(item->p_meta, json);
    AddHTTPOptions(item, fmt);
    input_item_node_AppendItem(node, item);
    input_item_Release(item);

    return VLC_SUCCESS;
}

static int ReadDir(stream_t *s, input_item_node_t *node)
{
    struct ytdl_playlist *sys = s->p_sys;
    const struct json_value *v = json_get(&sys->json, "entries");

    if (v == NULL) /* Single item */
        return ReadItem(s, node, &sys->json);

    /* Playlist: parse each entry */
    if (v->type != JSON_ARRAY)
        return VLC_EGENERIC;

    for (size_t i = 0; i < v->array.size; i++) {
         const struct json_value *e = &v->array.entries[i];

         if (e->type == JSON_OBJECT)
             ReadItem(s, node, &e->object);
    }

    return VLC_SUCCESS;
}

static int Control(stream_t *s, int query, va_list args)
{
    switch (query)
    {
        case STREAM_CAN_SEEK:
        case STREAM_CAN_FASTSEEK:
        case STREAM_CAN_PAUSE:
        case STREAM_CAN_CONTROL_PACE:
            *va_arg(args, bool *) = false;
            break;

        case STREAM_GET_TYPE:
            *va_arg(args, int *) = ITEM_TYPE_PLAYLIST;
            break;

        case STREAM_GET_PTS_DELAY:
            *va_arg(args, vlc_tick_t *) =
                 VLC_TICK_FROM_MS(var_InheritInteger(s, "network-caching"));
            break;

        default:
            return VLC_EGENERIC;

    }

    return VLC_SUCCESS;
}

static int DemuxNested(stream_t *s)
{
    struct ytdl_playlist *sys = s->p_sys;

    return demux_Demux(sys->source);
}

static int ControlNested(stream_t *s, int query, va_list args)
{
    struct ytdl_playlist *sys = s->p_sys;

    switch (query) {
        case DEMUX_GET_META: {
            vlc_meta_t *meta = va_arg(args, vlc_meta_t *);

            GetMeta(meta, &sys->json);
            return demux_Control(sys->source, query, meta);
        }

        default:
            return demux_vaControl(sys->source, query, args);
    }
}

static stream_t *vlc_demux_NewURL(vlc_object_t *obj, const char *url,
                                  es_out_t *out)
{
    stream_t *stream = vlc_stream_NewURL(obj, url);

    if (stream != NULL) {
        demux_t *demux = demux_New(obj, "any", url, stream, out);

        if (demux != NULL)
            return demux;

        vlc_stream_Delete(stream);
    }

    return NULL;
}

static void Close(vlc_object_t *obj)
{
    stream_t *s = (stream_t *)obj;
    struct ytdl_playlist *sys = s->p_sys;

    if (sys->source != NULL)
        vlc_stream_Delete(sys->source);

    json_free(&sys->json);
}

/* An explicitly deferred page must still play after queue restore or a
 * portable move. Do not persist or elevate a tool path from a playlist.
 * Honor an explicit native ytdl-path, searching Terrikon's installed
 * component locations only for its default name. */
static bool IsLazyTool(const char *path)
{
    struct stat info;
    if (!path || vlc_stat(path, &info) != 0 || !S_ISREG(info.st_mode))
        return false;
#ifndef _WIN32
    return access(path, X_OK) == 0;
#else
    return true;
#endif
}

static char *FindLazyTool(void)
{
    char *directory = NULL;
#ifdef _WIN32
    DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", NULL, 0);
    if (size && size <= 32768) {
        wchar_t *wide = vlc_alloc(size, sizeof(*wide));
        if (wide) {
            DWORD copied = GetEnvironmentVariableW(L"LOCALAPPDATA", wide, size);
            if (copied && copied < size) {
                char *local = FromWide(wide);
                if (local) {
                    if (asprintf(&directory, "%s/terrikon", local) < 0)
                        directory = NULL;
                    free(local);
                }
            }
            free(wide);
        }
    }
#else
    // Match Qt's GenericDataLocation, which does not follow an optional
    // portable VLC_USERDATA_PATH override.
    const char *data = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    if (data && data[0] == '/') {
        if (asprintf(&directory, "%s/terrikon", data) < 0)
            directory = NULL;
    } else if (home && home[0] == '/') {
        if (asprintf(&directory, "%s/.local/share/terrikon", home) < 0)
            directory = NULL;
    } else
        directory = config_GetUserDir(VLC_USERDATA_DIR);
#endif
    char *candidate = NULL;
    if (directory) {
        if (asprintf(&candidate, "%s/tools/yt-dlp" EXEEXT, directory) >= 0) {
            if (IsLazyTool(candidate)) {
                free(directory);
                return candidate;
            }
            free(candidate);
            candidate = NULL;
        }
        free(directory);
    }
    // The portable Windows package keeps libvlccore beside the executable.
    // A normal Linux installation can fall through to PATH.
    candidate = config_GetSysPath(VLC_PKG_LIB_DIR, "yt-dlp" EXEEXT);
    if (candidate && IsLazyTool(candidate))
        return candidate;
    free(candidate);
    candidate = config_GetSysPath(VLC_PKG_LIB_DIR, "tools/yt-dlp" EXEEXT);
    if (candidate && IsLazyTool(candidate))
        return candidate;
    free(candidate);
    return NULL;
}

/* For a deferred page use the formats selected by yt-dlp, not a new
 * ranking of the entire format list. Separate streams keep their own URL
 * and headers; a malformed selection must not turn into a silent video. */
static const struct json_object *PickLazyFormat(const struct json_object *entry,
                                                const struct json_object **audio)
{
    const struct json_value *formats = json_get(entry, "requested_formats");
    *audio = NULL;
    if (!formats)
        return json_get_str(entry, "url") ? entry : NULL;
    if (formats->type != JSON_ARRAY || formats->array.size != 2)
        return NULL;
    const struct json_object *video = NULL;
    for (size_t i = 0; i < formats->array.size; ++i)
    {
        const struct json_value *value = &formats->array.entries[i];
        if (value->type != JSON_OBJECT)
            return NULL;
        const struct json_object *format = &value->object;
        const char *v = json_get_str(format, "vcodec");
        const char *a = json_get_str(format, "acodec");
        if (!v || !a || !json_get_str(format, "url"))
            return NULL;
        if (strcmp(v, "none") && !strcmp(a, "none") && !video)
            video = format;
        else if (!strcmp(v, "none") && strcmp(a, "none") && !*audio)
            *audio = format;
        else
            return NULL;
    }
    return video && *audio ? video : NULL;
}

static int OpenCommon(vlc_object_t *obj, const char *src_url, bool lazyPage)
{
    stream_t *s = (stream_t *)obj;

    struct ytdl_playlist *sys = vlc_obj_malloc(obj, sizeof (*sys));
    if (unlikely(sys == NULL))
        return VLC_EGENERIC;

    char *path = var_InheritString(obj, "ytdl-path");
    if (unlikely(path == NULL))
        return VLC_EINVAL;
    if (lazyPage && !strcmp(path, "yt-dlp" EXEEXT)) {
        char *installed = FindLazyTool();
        if (installed) {
            free(path);
            path = installed;
        }
    }

    struct ytdl_json jsdata = {
        .logger = s->obj.logger,
        .deadline = vlc_tick_now() + YTDL_TIMEOUT,
    };
    struct ytdl_process child;
    const char *argv[14] = { path };
    unsigned count = 1;
    char sort[64];
    if (lazyPage) {
        int64_t resolution = var_InheritInteger(s, "preferred-resolution");
        if (resolution <= 0)
            resolution = 1080;
        snprintf(sort, sizeof(sort), "res:%" PRId64 ",ie_pref", resolution);
        argv[count++] = "--no-playlist";
        argv[count++] = "--format-sort-force";
        argv[count++] = "-S";
        argv[count++] = sort;
        argv[count++] = "-f";
        argv[count++] = "bv*+ba/b";
    } else
        argv[count++] = "--flat-playlist";
    argv[count++] = "--dump-single-json";
    argv[count++] = "--batch-file";
    argv[count++] = "-";
    argv[count] = NULL;

    jsdata.fd = ytdl_popen(&child, argv, src_url, jsdata.deadline);

    if (jsdata.fd == -1) {
        msg_Dbg(obj, "cannot start %s: %s", path, vlc_strerror_c(errno));
        free(path);
        return VLC_EGENERIC;
    }

    free(path);

    int val = json_parse(&jsdata, &sys->json);

    vlc_close(jsdata.fd);
    ytdl_reap(&child);

    if (val == 0 && (jsdata.failed || vlc_killed())) {
        json_free(&sys->json);
        val = 1;
    }
    if (val) {
        /* Location not handled */
        if (vlc_tick_now() >= jsdata.deadline)
            msg_Warn(s, "extractor timed out");
        else if (!vlc_killed())
            msg_Dbg(s, "cannot extract infos");
        return VLC_EGENERIC;
    }

    s->p_sys = sys;
    sys->source = NULL;

    if (json_get(&sys->json, "entries") != NULL) {
        if (lazyPage) {
            json_free(&sys->json);
            return VLC_EGENERIC;
        }
        /* Playlist */
        s->pf_readdir = ReadDir;
        s->pf_control = Control;
        return VLC_SUCCESS;
    }

    /* Redirect if there is a single URL, so that we can refresh it every
     * time it is opened.
     */
    const struct json_object *audio = NULL;
    const struct json_object *fmt = lazyPage ? PickLazyFormat(&sys->json, &audio)
                                             : PickFormat(s, &sys->json);
    stream_t *demux = NULL;

    if (fmt != NULL) {
        const char *url = lazyPage ? json_get_str(fmt, "url") : FormatURL(fmt);

        if (url != NULL) {
            sys->esout.out.cbs = &ytdl_esout_cbs;
            sys->esout.target = s->out;
            /* Language of the format yt-dlp would itself select */
            sys->esout.lang = json_get_str(&sys->json, "language");

            if (sys->esout.lang != NULL)
                msg_Dbg(s, "preferred audio language: %s", sys->esout.lang);

            var_Create(obj, "ytdl", VLC_VAR_BOOL);
            SetHTTPHeaders(obj, fmt);
            demux = vlc_demux_NewURL(obj, url, &sys->esout.out);
            if (demux && audio) {
                const struct json_object *headers = json_get_object(audio, "http_headers");
                const char *agent = headers ? json_get_str(headers, "User-Agent") : NULL;
                const char *referrer = headers ? json_get_str(headers, "Referer") : NULL;
                if (vlc_access_SetTemporaryAudioSlave(s, json_get_str(audio, "url"),
                                                      agent, referrer) != VLC_SUCCESS) {
                    vlc_stream_Delete(demux);
                    demux = NULL;
                }
            }

            if (demux == NULL)
                msg_Err(s, "cannot open the extracted stream");
            else
                msg_Dbg(s, "redirecting to the extracted stream");
         }
    }

    if (demux == NULL) {
        json_free(&sys->json);
        return VLC_EGENERIC;
    }

    s->pf_demux = DemuxNested;
    s->pf_control = ControlNested;
    sys->source = demux;
    return VLC_SUCCESS;
}

static int OpenFilter(vlc_object_t *obj)
{
    stream_t *s = (stream_t *)obj;

    if (s->psz_url == NULL)
        return VLC_EGENERIC;
    if (strncasecmp(s->psz_url, "http:", 5)
     && strncasecmp(s->psz_url, "https:", 6))
        return VLC_EGENERIC;
    if (!var_InheritBool(obj, "ytdl"))
        return VLC_EGENERIC;

    return OpenCommon(obj, s->psz_url, false);
}

static int OpenAccess(vlc_object_t *obj)
{
    stream_t *s = (stream_t *)obj;
    const char *url = s->psz_url;

    assert(url != NULL);

    if (vlc_ascii_strncasecmp(url, "ytdl://", 7) == 0)
        url += 7;

    if (strncmp(url, "page/", 5) == 0) {
        char *page = vlc_uri_decode_duplicate(url + 5);
        if (!page)
            return VLC_EGENERIC;
        vlc_url_t parsed;
        int val = vlc_UrlParse(&parsed, page);
        if (val == 0 && parsed.psz_host && *parsed.psz_host && parsed.psz_protocol
            && (!vlc_ascii_strcasecmp(parsed.psz_protocol, "http")
                || !vlc_ascii_strcasecmp(parsed.psz_protocol, "https")))
            val = OpenCommon(obj, page, true);
        else
            val = VLC_EGENERIC;
        vlc_UrlClean(&parsed);
        free(page);
        return val;
    }
    return OpenCommon(obj, url, false);
}

vlc_module_begin()
    set_shortname("YT-DL")
    set_description("YT-DL extractor")
    set_subcategory(SUBCAT_INPUT_STREAM_FILTER)
    set_capability("demux", 7)
    set_callbacks(OpenFilter, Close)
    add_bool("ytdl", true, N_("Enable YT-DL"), NULL)
        change_safe()
    add_loadfile("ytdl-path", "yt-dlp" EXEEXT,
                 N_("Path to YT-DLP"), N_("Path to YT-DLP"))

    add_submodule()
    set_capability("access", 0)
    add_shortcut("ytdl")
    set_callbacks(OpenAccess, Close)
vlc_module_end()
