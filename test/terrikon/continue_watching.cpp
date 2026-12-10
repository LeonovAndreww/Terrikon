// SPDX-License-Identifier: GPL-2.0-or-later
#include <vlc_common.h>
#include <vlc_media_library.h>
extern "C" {
struct libvlc_int_t;
libvlc_int_t *libvlc_InternalCreate();
int libvlc_InternalInit(libvlc_int_t *, int, const char *[]);
int libvlc_InternalAddIntf(libvlc_int_t *, const char *);
void libvlc_InternalCleanup(libvlc_int_t *);
void libvlc_InternalDestroy(libvlc_int_t *);
}
#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QQuickItem>
#include <QQuickWindow>
#include <QQmlEngine>
#include <QThread>
#include <cassert>
#include <cmath>
#include <functional>
#include <cstdio>
#include <cstdlib>

static QQmlEngine *engineFor(QQuickItem *item)
{
    if (auto *engine = qmlEngine(item))
        return engine;
    for (auto *child : item->childItems())
        if (auto *e = engineFor(child))
            return e;
    return nullptr;
}

static QQuickItem *visibleText(QQuickItem *item, QStringView text)
{
    if (!item->isVisible()) return nullptr;
    if (item->property("text").toString() == text) return item;
    for (auto *child : item->childItems())
        if (auto *found = visibleText(child, text))
            return found;
    return nullptr;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    const QString mode = QString::fromUtf8(argv[1]);
    const auto mrl = QUrl::fromLocalFile(QString::fromUtf8(argv[2])).toEncoded();
    const char *opts[] = {"terrikon", "--no-ignore-config", "--no-qt-system-tray",
        "--media-library", "--aout=adummy", "--no-qt-privacy-ask", "--qt-compositor=dummy", "--no-plugins-cache"};
    auto *core = libvlc_InternalCreate();
    assert(core && libvlc_InternalInit(core, std::size(opts), opts) == 0);
    auto *ml = (vlc_ml_instance_get)(reinterpret_cast<vlc_object_t *>(core));
    assert(ml);

    if (mode == "hide") {
        auto *item = vlc_ml_new_external_media(ml, mrl.constData());
        assert(item);
        auto id = item->i_id;
        vlc_ml_media_release(item);
        assert(vlc_ml_media_set_type(ml, id, VLC_ML_MEDIA_TYPE_VIDEO) == VLC_SUCCESS);
        assert(vlc_ml_media_update_progress(ml, id, .37) == VLC_SUCCESS);
    }
    const auto confirmHistory = [&] {
        auto *list = vlc_ml_list_video_history(ml, nullptr);
        assert(list && list->i_nb_items == 1);
        assert(std::abs(list->p_items[0].f_progress - .37) < .001);
        vlc_ml_media_list_release(list);
    };
    confirmHistory();
    assert(libvlc_InternalAddIntf(core, "qt") == 0);
    auto *app = QCoreApplication::instance();
    const auto gui = [&](const auto &cb) {
        assert(QMetaObject::invokeMethod(app, cb, Qt::BlockingQueuedConnection));
    };
    const auto waitFor = [&](const char *name, const std::function<bool()> &cond) {
        for (int i = 0; i < 180; ++i) {
            bool ok = false;
            gui([&] { ok = cond(); });
            if (ok) return;
            QThread::msleep(50);
        }
        std::fprintf(stderr, "Failed: %s\n", name);
        std::abort();
    };
    QQuickWindow *win = nullptr;
    QObject *ctx = nullptr, *dialogs = nullptr;
    waitFor("main window", [&] {
        for (auto *candidate : QGuiApplication::topLevelWindows())
            if (auto *w = qobject_cast<QQuickWindow *>(candidate))
                if (auto *e = engineFor(w->contentItem())) {
                    win = w;
                    ctx = e->singletonInstance<QObject *>("VLC.MainInterface", "MainCtx");
                    dialogs = e->singletonInstance<QObject *>("VLC.Dialogs", "DialogsProvider");
                    return ctx && dialogs;
                }
        return false;
    });
    bool initialGrid = false;
    gui([&] {
        win->resize(1200, 800);
        initialGrid = ctx->property("gridView").toBool();
    });
    const auto checkView = [&](bool expected) {
        waitFor(expected ? "show row" : "hide row", [&] {
            return ctx->property("showContinueWatching").isValid()
                && ctx->property("showContinueWatching").toBool() == expected
                && (visibleText(win->contentItem(), u"Continue Watching") != nullptr) == expected;
        });
        confirmHistory();
    };
    const auto change = [&](bool current, bool next, bool save) {
        gui([&] { assert(QMetaObject::invokeMethod(dialogs, "prefsDialog")); });
        QCheckBox *check = nullptr;
        QDialogButtonBox *buttons = nullptr;
        waitFor("real Preferences checkbox", [&] {
            for (auto *w : QApplication::topLevelWidgets()) {
                if (!w->isVisible()) continue;
                check = w->findChild<QCheckBox *>("showContinueWatching");
                buttons = w->findChild<QDialogButtonBox *>();
                if (check && buttons && check->isVisible()) return true;
            }
            return false;
        });
        gui([&] {
            assert(check->isChecked() == current);
            if (check->isChecked() != next) check->click();
            assert(check->isChecked() == next);
            assert(ctx->property("showContinueWatching").toBool() == current);
            for (auto *button : buttons->buttons()) {
                if (buttons->buttonRole(button) == (save ? QDialogButtonBox::AcceptRole : QDialogButtonBox::RejectRole)) {
                    button->click();
                    return;
                }
            }
            std::abort();
        });
        waitFor("dialog closed", [&] { return !dialogs->property("prefsDialogVisible").toBool(); });
        checkView(save ? next : current);
    };
    if (mode == "hide") {
        checkView(true);
        change(true, false, false);
        change(true, false, true);
    } else if (mode == "restore") {
        checkView(false);
        change(false, true, true);
    } else {
        assert(mode == "shown");
        checkView(true);
    }
    gui([&] { assert(ctx->setProperty("gridView", !initialGrid)); });
    checkView(mode != "hide");

    libvlc_InternalCleanup(core);
    libvlc_InternalDestroy(core);
    std::printf("PASS %s: real Home, preferences, saved progress\n", qPrintable(mode));
    std::fflush(stdout);
    // The test build unloads the ML plugin at core shutdown. Some ML builds
    // retain its logger until C++ static teardown, after its code is unmapped.
    // Core cleanup and disk writes have already completed.
    std::_Exit(EXIT_SUCCESS);
}
