/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Two roles on a private session bus:
 *   serve NAME ok|refuse|hang   another player, which prints the requests it
 *                          gets; it never answers with "hang"
 *   start [FILES]          the start of Terrikon with --started-from-file;
 *                          exits with 0 after handing over, 42 to open here */
#include <vlc_common.h>
#include <vlc_interface.h>
#include <vlc_variables.h>
#include "../../src/libvlc.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Only what system_Configure() asks of the core */
#undef var_InheritBool
#undef var_GetString
#undef msg_Err
#undef msg_Warn
#undef msg_Dbg
#define var_InheritBool(o, name) ((void)(o), !strcmp(name, "started-from-file") \
    || !strcmp(name, "one-instance-when-started-from-file"))
#define var_GetString(o, name) ((void)(o), strdup("org.mpris.MediaPlayer2.x.instance1"))
#define msg_Err(o, ...) ((void)(o), fprintf(stderr, __VA_ARGS__), fputc('\n', stderr))
#define msg_Warn msg_Err
#define msg_Dbg(o, ...) ((void)(o))
#include "../../src/posix/specific.c"

static int serve(const char *name, const char *mode)
{
    const bool refuse = !strcmp(mode, "refuse"), hang = !strcmp(mode, "hang");
    DBusConnection *conn = dbus_bus_get(DBUS_BUS_SESSION, NULL);
    if (conn == NULL || dbus_bus_request_name(conn, name,
            DBUS_NAME_FLAG_DO_NOT_QUEUE, NULL)
                != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER)
        return 1;
    puts("ready");
    fflush(stdout);
    while (dbus_connection_read_write(conn, -1))
        for (DBusMessage *req; (req = dbus_connection_pop_message(conn));
             dbus_message_unref(req))
        {
            const char *mrl = "", *after;
            dbus_bool_t play;
            DBusMessage *reply;
            if (dbus_message_is_method_call(req, "org.mpris.MediaPlayer2.TrackList",
                                            "AddTrack"))
                dbus_message_get_args(req, NULL, DBUS_TYPE_STRING, &mrl,
                    DBUS_TYPE_OBJECT_PATH, &after, DBUS_TYPE_BOOLEAN, &play,
                    DBUS_TYPE_INVALID);
            else if (!dbus_message_is_method_call(req, "org.mpris.MediaPlayer2",
                                                  "Raise"))
                continue;
            printf("%s %s\n", dbus_message_get_member(req), mrl);
            fflush(stdout);
            if (hang)
                continue;
            reply = refuse
                ? dbus_message_new_error(req, "org.example.Refused", "no")
                : dbus_message_new_method_return(req);
            dbus_connection_send(conn, reply, NULL);
            dbus_message_unref(reply);
        }
    return 0;
}

int main(int argc, char *argv[])
{
    if (argc == 4 && !strcmp(argv[1], "serve"))
        return serve(argv[2], argv[3]);
    system_Configure(NULL, argc - 2, (const char *const *)argv + 2);
    return 42;
}
