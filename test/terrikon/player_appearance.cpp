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

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QColorDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QMessageBox>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QPushButton>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSpinBox>
#include <QTimer>
#include <QTemporaryDir>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <memory>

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

double luminance(const QColor &c)
{
    const auto channel = [](double value) {
        return value <= .04045 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4);
    };
    return .2126 * channel(c.redF()) + .7152 * channel(c.greenF()) + .0722 * channel(c.blueF());
}

double contrast(const QColor &fg, const QColor &bg)
{
    const auto a = luminance(fg);
    const auto b = luminance(bg);
    return (std::max(a, b) + .05) / (std::min(a, b) + .05);
}

void chooseColor(QPushButton *button, const QColor &color, bool accept = true)
{
    QTimer::singleShot(0, [=] {
        for (auto *widget : QApplication::topLevelWidgets())
        {
            auto *picker = qobject_cast<QColorDialog *>(widget);
            if (picker && picker->isVisible())
            {
                picker->setCurrentColor(color);
                accept ? picker->accept() : picker->reject();
                return;
            }
        }
        qFatal("Accent color dialog did not open");
    });
    button->click();
}

QString duplicateStyle(QWidget *prefs, QComboBox *preset, const QDir &output)
{
    preset->setCurrentIndex(preset->findData(QStringLiteral("layered")));
    auto *copy = prefs->findChild<QAction *>("duplicatePlayerStyle");
    assert(copy);
    QTimer::singleShot(0, [output] {
        for (auto *widget : QApplication::topLevelWidgets())
        {
            if (!widget->isVisible())
                continue;
            auto *name = widget->findChild<QLineEdit *>("playerStyleName");
            auto *buttons = widget->findChild<QDialogButtonBox *>();
            if (!name || !buttons)
                continue;
            name->setText(QStringLiteral("Night field sample"));
            assert(widget->grab().save(output.filePath("appearance-style-editor.png")));
            auto *save = buttons->button(QDialogButtonBox::Save);
            assert(save && save->isEnabled());
            save->click();
            return;
        }
        qFatal("Style editor did not open");
    });
    copy->trigger();
    const auto id = preset->currentData().toString();
    assert(id.startsWith("user-"));
    return id;
}

void selectStyleFile(QAction *action, const QString &path)
{
    assert(action);
    QTimer::singleShot(0, [path] {
        for (auto *widget : QApplication::topLevelWidgets())
            if (auto *dialog = qobject_cast<QFileDialog *>(widget); dialog && dialog->isVisible())
            {
                dialog->selectFile(path);
                assert(QMetaObject::invokeMethod(dialog, "accept"));
                return;
            }
        qFatal("Style file dialog did not open");
    });
    action->trigger();
}

void roundTripStyle(QWidget *prefs, QComboBox *preset, const QString &original)
{
    QTemporaryDir output;
    assert(output.isValid());
    const auto path = QDir(output.path()).filePath(QStringLiteral("appearance-export.json"));
    selectStyleFile(prefs->findChild<QAction *>("exportPlayerStyle"), path);
    assert(QFileInfo(path).size() > 0);
    selectStyleFile(prefs->findChild<QAction *>("importPlayerStyle"), path);
    const auto imported = preset->currentData().toString();
    assert(imported.startsWith("user-") && imported != original);
    auto *remove = prefs->findChild<QAction *>("removePlayerStyle");
    assert(remove);
    QTimer::singleShot(0, [] {
        for (auto *widget : QApplication::topLevelWidgets())
            if (auto *box = qobject_cast<QMessageBox *>(widget); box && box->isVisible())
            {
                box->button(QMessageBox::Yes)->click();
                return;
            }
        qFatal("Delete confirmation did not open");
    });
    remove->trigger();
    assert(preset->findData(imported) == -1);
    preset->setCurrentIndex(preset->findData(original));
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

    QQmlComponent sampleComponent(engine);
    sampleComponent.setData(R"qml(
        import QtQuick
        import VLC.Style
        Item {
            property color baseFill: view.bg.primary
            property color link: view.fg.link
            property color fill: button.bg.primary
            property color ink: button.fg.primary
            property color pressedFill: down.bg.primary
            property color pressedInk: down.fg.primary
            property color disabledFill: disabled.bg.primary
            ColorContext { id: view; palette: VLCStyle.palette; colorSet: ColorContext.View }
            ColorContext { id: button; palette: VLCStyle.palette; colorSet: ColorContext.ButtonAccent }
            ColorContext { id: down; palette: VLCStyle.palette; colorSet: ColorContext.ButtonAccent; pressed: true }
            ColorContext { id: disabled; palette: VLCStyle.palette; colorSet: ColorContext.ButtonAccent; enabled: false }
        }
    )qml", QUrl());
    if (sampleComponent.isError())
        qFatal("%s", qPrintable(sampleComponent.errorString()));
    std::unique_ptr<QObject> sample(sampleComponent.create());
    assert(sample);
    const auto color = [&](const char *name) { return sample->property(name).value<QColor>(); };
    const auto verifyAccent = [&](const QColor &fill) {
        assert(color("fill") == fill);
        assert(color("pressedFill") != fill);
        assert(contrast(color("ink"), fill) >= 4.5);
        assert(contrast(color("pressedInk"), color("pressedFill")) >= 4.5);
        assert(contrast(color("link"), color("baseFill")) >= 4.5);
    };
    const auto accent = [&] { return ctx->property("accentColor").toString(); };

    const auto material = [&] { return ctx->property("playerSurfacePreset").toString(); };
    const auto strength = [&] { return ctx->property("playerTransparency").toInt(); };
    const auto reduce = [&] { return ctx->property("playerReduceTransparency").toBool(); };
    const auto blur = [&] { return ctx->property("glassEffects").toBool(); };

    if (restart)
    {
        assert(material().startsWith("user-") && strength() == 64 && !reduce() && !blur());
        assert(ctx->property("playerSurfaceStyle").toMap().value("fallback").value<QColor>() == QColor("#262a38"));
        assert(scheme->property("current").toString() == "Night");
        assert(accent() == "#263467");
        verifyAccent(QColor("#263467"));
        return;
    }

    assert(material() == "classic" && strength() == 100 && !reduce() && blur());
    assert(accent() == "mono");
    const QColor initialAccent = color("fill");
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
        auto *accentMode = prefs->findChild<QComboBox *>("accentColorMode");
        auto *accentButton = prefs->findChild<QPushButton *>("accentColorButton");
        assert(schemePicker && preset && amount && glass && reduced && accentMode && accentButton);
        assert(!accentButton->isEnabled());
        const QColor disabledFill = color("disabledFill");
        if (!save)
        {
            accentMode->setCurrentIndex(accentMode->findData(QStringLiteral("default")));
            const auto terrikonOrange = color("fill");
            assert(terrikonOrange == QColor("#ff8800") || terrikonOrange == QColor("#ff610a"));
            verifyAccent(terrikonOrange);
            accentMode->setCurrentIndex(accentMode->findData(QStringLiteral("system")));
            const QPalette original = QApplication::palette();
            QPalette system = original;
            system.setColor(QPalette::Accent, QColor("#2d7772"));
            QApplication::setPalette(system);
            verifyAccent(QColor("#2d7772"));
            QApplication::setPalette(original);
        }
        accentMode->setCurrentIndex(accentMode->findData(QStringLiteral("custom")));
        assert(accentButton->isEnabled());
        if (!save)
        {
            for (const QColor extreme : {QColor(Qt::black), QColor(Qt::white)})
            {
                chooseColor(accentButton, extreme);
                verifyAccent(extreme);
            }
        }
        const QColor chosen = save ? QColor("#263467") : QColor("#f9eb7a");
        chooseColor(accentButton, chosen);
        assert(accent() == chosen.name());
        assert(color("disabledFill") == disabledFill);
        const int oldScheme = schemePicker->currentIndex();
        for (int schemeIndex = 0; schemeIndex < schemePicker->count(); ++schemeIndex)
        {
            schemePicker->setCurrentIndex(schemeIndex);
            verifyAccent(chosen);
        }
        schemePicker->setCurrentIndex(oldScheme);
        chooseColor(accentButton, QColor("#f02030"), false);
        assert(accent() == chosen.name());
        assert(amount->minimum() == 0 && amount->maximum() == 100);
        assert(preset->count() >= 5);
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
            const auto custom = duplicateStyle(prefs, preset, output);
            assert(material() == custom);
            roundTripStyle(prefs, preset, custom);
            assert(material() == custom);
            assert(ctx->property("playerSurfaceStyle").toMap().value("fallback").value<QColor>() == QColor("#262a38"));
            auto *group = prefs->findChild<QWidget *>("playerAppearanceBox");
            assert(group && group->grab().save(output.filePath("appearance-accent-night.png")));
            assert(QMetaObject::invokeMethod(prefs, "save"));
            assert(material() == custom && strength() == 64 && !reduce() && !blur());
            assert(accent() == chosen.name());
            verifyAccent(chosen);
        }
        else
        {
            auto *group = prefs->findChild<QWidget *>("playerAppearanceBox");
            assert(group);
            assert(group->grab().save(output.filePath("appearance-accent.png")));
            reduced->setChecked(true);
            static_cast<QDialog *>(prefs)->reject();
            assert(material() == "classic" && strength() == 100 && !reduce() && blur());
            assert(accent() == "mono" && color("fill") == initialAccent);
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
        "--no-qt-system-tray", "--no-qt-privacy-ask",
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
