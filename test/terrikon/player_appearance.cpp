// SPDX-License-Identifier: GPL-2.0-or-later
// The normal VLC entry point starts the interface after core initialization.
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
#include <QComboBox>
#include <QDir>
#include <QDialog>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSpinBox>

#include <cassert>

namespace
{
QQmlEngine *findEngine(QQuickItem *item)
{
    if (auto *engine = qmlEngine(item))
        return engine;
    for (auto *child : item->childItems())
        if (auto *engine = findEngine(child))
            return engine;
    return nullptr;
}

QWidget *findPrefs()
{
    for (auto *widget : QApplication::topLevelWidgets())
        if (widget->isVisible() && widget->inherits("PrefsDialog"))
            return widget;
    return nullptr;
}

void exercise(const QDir &output, bool restart)
{
    QQmlEngine *engine = nullptr;
    for (auto *window : QGuiApplication::topLevelWindows())
        if (auto *quick = qobject_cast<QQuickWindow *>(window))
            if ((engine = findEngine(quick->contentItem())))
                break;
    assert(engine);

    auto *ctx = engine->singletonInstance<QObject *>("VLC.MainInterface", "MainCtx");
    auto *dialogs = engine->singletonInstance<QObject *>("VLC.Dialogs", "DialogsProvider");
    assert(ctx && dialogs);
    auto *scheme = ctx->property("colorScheme").value<QObject *>();
    assert(scheme);

    const auto material = [&] { return ctx->property("playerSurfacePreset").toString(); };
    const auto strength = [&] { return ctx->property("playerTransparency").toInt(); };
    const auto reduce = [&] { return ctx->property("playerReduceTransparency").toBool(); };
    const auto blur = [&] { return ctx->property("glassEffects").toBool(); };

    if (restart)
    {
        assert(material() == "layered" && strength() == 64 && !reduce() && !blur());
        assert(scheme->property("current").toString() == "Night");
        return;
    }

    assert(material() == "classic" && strength() == 100 && !reduce() && blur());
    for (bool save : {false, true})
    {
        assert(QMetaObject::invokeMethod(dialogs, "prefsDialog"));
        auto *prefs = findPrefs();
        assert(prefs);
        auto *schemePicker = prefs->findChild<QComboBox *>("colorSchemeComboBox");
        auto *preset = prefs->findChild<QComboBox *>("playerSurfacePresetCombo");
        auto *amount = prefs->findChild<QSpinBox *>("playerTransparencySpin");
        auto *glass = prefs->findChild<QCheckBox *>("playerBlurCheck");
        auto *reduced = prefs->findChild<QCheckBox *>("playerReduceTransparencyCheck");
        assert(schemePicker && preset && amount && glass && reduced);
        assert(amount->minimum() == 0 && amount->maximum() == 100);
        assert(preset->count() == 5);
        preset->setCurrentIndex(preset->findData(QString::fromLatin1(save ? "layered" : "fluid")));
        amount->setValue(save ? 64 : 38);
        assert(material() == (save ? "layered" : "fluid") && strength() == (save ? 64 : 38));
        assert(blur());
        reduced->setChecked(true);
        assert(!blur() && reduce() && !amount->isEnabled());
        reduced->setChecked(false);
        assert(blur() && !reduce() && amount->isEnabled());
        if (save)
        {
            const int night = schemePicker->findText(QStringLiteral("Night"));
            assert(night >= 0);
            schemePicker->setCurrentIndex(night);
            glass->setChecked(false);
            assert(!blur());
            assert(QMetaObject::invokeMethod(prefs, "save"));
            assert(material() == "layered" && strength() == 64 && !reduce() && !blur());
        }
        else
        {
            auto *group = prefs->findChild<QWidget *>("playerAppearanceBox");
            assert(group);
            assert(group->grab().save(output.filePath("appearance-controls.png")));
            reduced->setChecked(true);
            assert(group->grab().save(output.filePath("appearance-reduced.png")));
            static_cast<QDialog *>(prefs)->reject();
            assert(material() == "classic" && strength() == 100 && !reduce() && blur());
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
    }
}
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    const char *options[] = {
        "terrikon", "--no-ignore-config", "--no-auto-preparse", "--aout=adummy", "--no-media-library",
        "--no-qt-updates-notif", "--no-qt-system-tray", "--no-qt-privacy-ask",
        "--qt-compositor=dummy", "--no-plugins-cache", nullptr,
    };
    auto *vlc = libvlc_InternalCreate();
    assert(vlc && libvlc_InternalInit(vlc, sizeof(options) / sizeof(*options) - 1, options) == 0);
    assert(libvlc_InternalAddIntf(vlc, "qt") == 0);
    auto *app = QCoreApplication::instance();
    assert(app);
    const QDir output(QString::fromLocal8Bit(argv[1]));
    const bool restart = QByteArray(argv[2]) == "restart";
    const bool ok = QMetaObject::invokeMethod(app, [&] { exercise(output, restart); },
                                              Qt::BlockingQueuedConnection);
    assert(ok);
    libvlc_InternalCleanup(vlc);
    libvlc_InternalDestroy(vlc);
}
