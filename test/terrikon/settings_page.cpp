// SPDX-License-Identifier: GPL-2.0-or-later
// Runs the real Preferences dialog on options with the defaults written in the
// sources, and checks the previews on its pages and what is saved.
// Only the player and the configuration store behind it are stand-ins.

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "dialogs/preferences/complete_preferences.hpp"
#include "dialogs/preferences/expert_view.hpp"
#include "dialogs/preferences/preferences.hpp"
#include "dialogs/preferences/settings_page_model.hpp"
#include "dialogs/preferences/settings_preview_panel.hpp"
#include "maininterface/mainctx.hpp"
#include "terrikon/diagnostics.hpp"
#include "terrikon/player_aids.hpp"
#include "terrikon/settings_preview.hpp"

#include <vlc_config_cat.h>
#include <vlc_media_library.h>
#include <vlc_modules.h>
#include <vlc_plugin.h>
#include <vlc_variables.h>

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QEnterEvent>
#include <QFile>
#include <QFontDatabase>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QResource>
#include <QScrollArea>
#include <QSet>
#include <QSignalSpy>
#include <QStyle>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTranslator>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

class vlc::Compositor {}; // the interface object owns one

namespace
{

using namespace prefs;

void check(bool ok, const QString &what)
{
    if (ok)
        return;
    std::fprintf(stderr, "FAILED: %s\n", qPrintable(what));
    std::exit(1);
}

QString read(const QString &path)
{
    QFile file(path);
    check(file.open(QIODevice::ReadOnly), path);
    return QString::fromUtf8(file.readAll());
}

// The font in the table that the default is compared with.
const QString exampleFont = QStringLiteral("Courier New");

// Stands for the default of the subtitles, which depends on the system. The
// list of fonts can only show one that is there.
QString installedFont()
{
    if (QFontDatabase::hasFamily(QStringLiteral("Arial")))
        return QStringLiteral("Arial");
    for (const QString &family : QFontDatabase::families())
        if (family != exampleFont && !QFontDatabase::isPrivateFamily(family) && QFontDatabase::isSmoothlyScalable(family))
            return family;
    check(false, QStringLiteral("a font is installed"));
    return {};
}

// The options and their defaults, as declared in the sources.
QHash<QString, QVariant> declaredDefaults(const QString &repo)
{
    QHash<QString, QVariant> result;
    QString code = read(repo + "/modules/gui/qt/qt.cpp") + read(repo + "/src/libvlc-module.c")
                 + read(repo + "/modules/gui/skins2/src/skin_main.cpp");
    for (const char *module : {"audio_output/mmdevice.c", "audio_output/waveout.c", "audio_output/alsa.c",
             "audio_output/oss.c", "audio_output/kai.c", "audio_output/file.c", "audio_filter/normvol.c",
             "misc/audioscrobbler.c", "video_output/win32/direct3d9.c", "text_renderer/freetype/freetype.c",
             "codec/subsdec.c", "codec/avcodec/avcodec.c", "demux/mkv/mkv.cpp", "demux/avi/avi.c",
             "access/live555.cpp", "access/cdda.c"})
        code += read(repo + "/modules/" + module);
    code += read(repo + "/modules/codec/x264.c").replace("SOUT_CFG_PREFIX \"", "\"sout-x264-");
    code += read(repo + "/modules/video_filter/postproc.c").replace("FILTER_PREFIX \"", "\"postproc-");
    const QString font = installedFont();
    const QHash<QString, QString> constants {{"ppsz_replay_gain_mode[0]", "none"}, {"DEFAULT_FAMILY", font}, {"DEFAULT_FONT_FILE", font},
        {"SUBPICTURE_ALIGN_BOTTOM", "8"}, {"MS_FROM_VLC_TICK(DEFAULT_PTS_DELAY)", "300"}, {"PP_QUALITY_MAX", "6"},
        {"DVD_DEVICE", ""}, {"VCD_DEVICE", ""}, {"CD_DEVICE", ""}};
    static const QRegularExpression define(QStringLiteral("#define (TERRIKON_COMPAT_\\w+_OPT) (\"[^\"]+\")"));
    for (auto it = define.globalMatch(read(repo + "/include/vlc_terrikon_compat.h")); it.hasNext();)
    {
        const auto match = it.next();
        code.replace(QRegularExpression(match.captured(1) + QStringLiteral("\\b")), match.captured(2));
    }
    static const QRegularExpression option(QStringLiteral(
        "add_(bool|integer|float|string|loadfile|savefile|directory|font|password|module|module_list|rgb|integer_with_range|float_with_range)\\s*\\(\\s*\"([^\"]+)\"\\s*(?:/\\*.*?\\*/)?,\\s*([^,]+),"));
    for (auto it = option.globalMatch(code); it.hasNext();)
    {
        const auto match = it.next();
        const QString type = match.captured(1);
        // add_module() has the kind of the module before the default.
        const QString word = type.startsWith(QLatin1String("module"))
            ? code.mid(match.capturedEnd(), 80).section(QLatin1Char(','), 0, 0).trimmed() : match.captured(3).trimmed();
        const QString value = constants.value(word, word);
        QVariant parsed;
        if (type == QLatin1String("bool"))
            parsed = value == QLatin1String("true");
        else if (type.startsWith(QLatin1String("float")))
            parsed = QString(value).remove(QLatin1Char('f')).toDouble();
        else if (type.startsWith(QLatin1String("integer")) || type == QLatin1String("rgb"))
            parsed = value == QLatin1String("NOTIFICATION_MINIMIZED") ? 1
                   : value == QLatin1String("MainCtx::RAISE_VIDEO") ? 1
                   : value == QLatin1String("VLC_PLAYER_RESTORE_PLAYBACK_POS_ASK") ? 1 : value.toLongLong(nullptr, 0);
        else
            parsed = value == QLatin1String("NULL") || value == QLatin1String("nullptr") ? QString() : QString(value).remove(QLatin1Char('"'));
        result.insert(match.captured(2), parsed);
    }
    for (const auto &aid : terrikon::playerAids)
        result.insert(QLatin1String(aid.option), aid.defaultEnabled);
    return result;
}

// The configuration store. All options are in one module.
struct Option
{
    module_config_t item = {};
    std::string name;
    std::vector<int64_t> choices;
    std::vector<std::string> texts, values; // without values the texts are the values
};
std::map<std::string, Option> store;
std::string mainModule = "core", skinsModule = "skins2";
// Only asked whether they exist.
const std::set<std::string> otherModules {"normvol", "freetype", "live555", "audioscrobbler", "cdda", "mmdevice", "waveout", "dbus"};

bool isString(const module_config_t &item) { return CONFIG_CLASS(item.i_type) == CONFIG_ITEM_STRING; }

void fillStore(const QHash<QString, QVariant> &defaults)
{
    for (auto it = defaults.cbegin(); it != defaults.cend(); ++it)
    {
        const std::string name = it.key().toStdString();
        Option &option = store[name];
        option.name = name;
        auto &item = option.item;
        item.psz_name = item.psz_text = option.name.c_str();
        if (it->typeId() == QMetaType::Bool)
        {
            item.i_type = CONFIG_ITEM_BOOL;
            item.orig.i = it->toBool();
        }
        else if (it->typeId() == QMetaType::Double)
        {
            item.i_type = CONFIG_ITEM_FLOAT;
            item.orig.f = it->toFloat();
            item.max.f = 100;
        }
        else if (it->typeId() == QMetaType::QString)
        {
            item.i_type = CONFIG_ITEM_STRING;
            item.orig.psz = strdup(qtu(it->toString()));
        }
        else
        {
            item.i_type = CONFIG_ITEM_INTEGER;
            item.orig.i = it->toLongLong();
            item.max.i = it.key().endsWith("transparency") ? 100 : 180;
        }
    }
    for (const auto &[name, count] : {std::pair{"qt-notification", 3}, {"qt-auto-raise", 4}, {"restore-playback-pos", 3}})
        for (int i = 0; i < count; ++i)
        {
            store[name].choices.push_back(i);
            store[name].texts.push_back("Choice " + std::to_string(i));
        }
    store["qt-waveform-style"].texts = {"curve", "bars", "mirror", "split", "off"};
    const auto choices = [](const char *name, std::vector<int64_t> values, std::vector<std::string> texts) {
        store.at(name).choices = std::move(values);
        store.at(name).texts = std::move(texts);
    };
    const auto strings = [](const char *name, std::vector<std::string> values, std::vector<std::string> texts = {}) {
        store.at(name).texts = texts.empty() ? values : std::move(texts);
        store.at(name).values = std::move(values);
    };
    choices("deinterlace", {0, -1, 1}, {"Off", "Automatic", "On"});
    choices("video-title-position", {0, 1, 2, 4, 8, 5, 6, 9, 10}, {"Center", "Left", "Right", "Top", "Bottom",
            "Top-Left", "Top-Right", "Bottom-Left", "Bottom-Right"});
    choices("secondary-sub-alignment", {-1, 0, 1, 2, 4, 8, 5, 6, 9, 10}, {"Unset", "Center", "Left", "Right", "Top",
            "Bottom", "Top-Left", "Top-Right", "Bottom-Left", "Bottom-Right"});
    choices("freetype-outline-thickness", {0, 2, 4, 6}, {"None", "Thin", "Normal", "Thick"});
    choices("avcodec-skiploopfilter", {0, 1, 2, 3, 4}, {"None", "Non-ref", "Bidir", "Non-key", "All"});
    choices("avi-index", {0, 1, 2, 3}, {"Ask for action", "Always fix", "Never fix", "Fix when necessary"});
    choices("mmdevice-passthrough", {0, 1, 2}, {"Disabled", "Enabled (AC3/DTS only)", "Enabled"});
    for (const char *wheel : {"hotkeys-y-wheel-mode", "hotkeys-x-wheel-mode"})
        choices(wheel, {-1, 0, 2, 3}, {"Ignore", "Volume control", "Position control", "Position control reversed"});
    strings("deinterlace-mode", {"auto", "discard", "blend", "mean", "bob", "linear", "x", "yadif", "yadif2x", "phosphor", "ivtc"},
            {"Auto", "Discard", "Blend", "Mean", "Bob", "Linear", "X", "Yadif", "Yadif (2x)", "Phosphor", "Film NTSC (IVTC)"});
    strings("aout", {"any", "mmdevice", "waveout", "afile", "none"}, {"Automatic", "Windows Multimedia Device output",
            "WaveOut audio output", "File audio output", "Disable"});
    strings("vout", {"any", "direct3d11", "direct3d9", "none"}, {"Automatic", "Direct3D11 video output",
            "Direct3D9 video output", "Disable"});
    strings("dec-dev", {"any", "d3d11va", "none"}, {"Automatic", "Direct3D11 video acceleration", "Disable"});
    strings("audio-visual", {"any", "visual", "none"}, {"Automatic", "Visualizer filter", "Disable"});
    strings("audio-replay-gain-mode", {"none", "track", "album"}, {"None", "Track", "Album"});
    for (const char *device : {"mmdevice-audio-device", "waveout-audio-device"})
        strings(device, {store.at(device).item.orig.psz, "speakers"}, {"Default", "Speakers"});
    strings("snapshot-format", {"png", "jpg", "tiff", "webp"});
    strings("subsdec-encoding", {"", "UTF-8", "CP1251"}, {"Default (Windows-1252)", "Universal (UTF-8)", "Russian (Windows-1251)"});
    strings("sout-x264-preset", {"ultrafast", "fast", "medium", "slow"});
    strings("sout-x264-tune", {"film", "animation", "grain"});
    strings("sout-x264-profile", {"baseline", "main", "high"});
    store.at("sub-text-scale").item.min.i = 10;
    store.at("sub-text-scale").item.max.i = 500;
    // The labels that come from the options.
    for (const auto &[name, text] : {std::pair{"freetype-color", "Text default color"}, {"freetype-outline-color", "Outline color"},
             {"hotkeys-y-wheel-mode", "Mouse wheel vertical axis control"},
             {"hotkeys-x-wheel-mode", "Mouse wheel horizontal axis control"},
             {"qt-disable-volume-keys", "Ignore keyboard volume buttons."}})
        store.at(name).item.psz_text = text;
    static const char *const keys[][3] = {{"key-toggle-fullscreen", "Fullscreen", "f"}, {"key-play-pause", "Play/Pause", "Space"},
        {"key-faster", "Faster", "+"}, {"key-slower", "Slower", "-"}, {"key-next", "Next", "n"}, {"key-prev", "Previous", "p"},
        {"key-stop", "Stop", "s"}, {"key-quit", "Quit", "Ctrl+q"}, {"key-vol-up", "Volume up", "Ctrl+Up"},
        {"key-vol-down", "Volume down", "Ctrl+Down"}, {"key-vol-mute", "Mute", "m"}};
    for (const auto &[name, text, key] : keys)
    {
        Option &option = store[name];
        option.name = name;
        option.item.psz_name = option.name.c_str();
        option.item.psz_text = text;
        option.item.i_type = CONFIG_ITEM_KEY;
        option.item.orig.psz = strdup(key);
    }
    config_ResetAll();
}

QStringList changedOptions()
{
    QStringList result;
    for (const auto &[name, option] : store)
        if (option.item.i_type == CONFIG_ITEM_FLOAT ? option.item.value.f != option.item.orig.f
            : isString(option.item) ? qfu(option.item.value.psz) != qfu(option.item.orig.psz)
            : option.item.value.i != option.item.orig.i)
            result << QString::fromStdString(name);
    return result;
}

struct Page
{
    QTemporaryDir folder;
    QSettings settings {folder.filePath("settings.ini"), QSettings::IniFormat};
    MainCtx context {folder.filePath("styles")};
    qt_intf_t intf {};
    QPointer<PrefsDialog> dialog;
    SPrefsPanel *panel;
    SettingsPageModel *model;
    SettingsSplit *split;

    explicit Page(int category = SPrefsInterface, bool crashDumpsKnown = true)
    {
        *terrikon::Diagnostics::instance() = {};
        if (!crashDumpsKnown)
            terrikon::Diagnostics::instance()->crashes.reset();
        intf.p_mi = &context;
        intf.mainSettings = &settings;
        dialog = new PrefsDialog(nullptr, &intf);
        open(category);
    }
    void open(int category)
    {
        dialog->findChild<SPrefsCatList *>()->switchPanel(category);
        for (auto *candidate : dialog->findChildren<SPrefsPanel *>())
            if (candidate->isVisibleTo(candidate->parentWidget()))
                panel = candidate;
        model = panel->findChild<SettingsPageModel *>();
        split = panel->findChild<SettingsSplit *>();
        check(model && split->panel(), QStringLiteral("the page has the panel"));
    }
    ~Page()
    {
        delete dialog;
        config_ResetAll();
    }

    // Save and Cancel delete the dialog.
    void press(const char *button)
    {
        for (auto *candidate : dialog->findChildren<QAbstractButton *>())
            if (candidate->window() == dialog && candidate->text() == qtr(button))
            {
                candidate->click();
                QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                return;
            }
        check(false, QStringLiteral("a button %1").arg(button));
    }

    template <typename T = QWidget>
    T *control(const char *name) const
    {
        auto *result = panel->findChild<T *>(QLatin1String(name));
        check(result, QStringLiteral("a control %1").arg(name));
        return result;
    }

    terrikon::SettingsPreviewModel &pictures() { return *dialog->settingsPreviewModel(); }
    QScrollArea *scroller() const
    {
        for (QWidget *w = model->control(1); ; w = w->parentWidget())
            if (auto *area = qobject_cast<QScrollArea *>(w))
                return area;
    }

    int row(const char *control) const
    {
        for (int i = 0; i < model->count(); ++i)
            if (QLatin1String(model->info(i).control) == QLatin1String(control))
                return i;
        check(false, QStringLiteral("row of %1").arg(control));
        return -1;
    }
};

}

// What the dialog needs of libvlccore: these come before the library.
extern "C" {
module_config_t *config_FindConfig(const char *name)
{
    const auto it = store.find(name);
    return it == store.end() ? nullptr : &it->second.item;
}
int64_t config_GetInt(const char *name) { return config_FindConfig(name) ? config_FindConfig(name)->value.i : -1; }
float config_GetFloat(const char *name) { return config_FindConfig(name) ? config_FindConfig(name)->value.f : -1; }
char *config_GetPsz(const char *name)
{
    const auto *item = config_FindConfig(name);
    return item && item->value.psz && *item->value.psz ? strdup(item->value.psz) : nullptr;
}
void config_PutInt(const char *name, int64_t value) { if (auto *item = config_FindConfig(name)) item->value.i = value; }
void config_PutFloat(const char *name, float value) { if (auto *item = config_FindConfig(name)) item->value.f = value; }
void config_PutPsz(const char *name, const char *value)
{
    if (auto *item = config_FindConfig(name))
    {
        free(item->value.psz);
        item->value.psz = value && *value ? strdup(value) : nullptr;
    }
}
ssize_t config_GetIntChoices(const char *name, int64_t **values, char ***texts)
{
    const auto &option = store[name];
    const size_t count = option.choices.size();
    *values = static_cast<int64_t *>(calloc(count + 1, sizeof(**values)));
    *texts = static_cast<char **>(calloc(count + 1, sizeof(**texts)));
    for (size_t i = 0; i < count; ++i)
    {
        (*values)[i] = option.choices[i];
        (*texts)[i] = strdup(option.texts[i].c_str());
    }
    return count;
}
ssize_t config_GetPszChoices(const char *name, char ***values, char ***texts)
{
    const auto &option = store[name];
    const size_t count = option.texts.size();
    *values = static_cast<char **>(calloc(count + 1, sizeof(**values)));
    *texts = static_cast<char **>(calloc(count + 1, sizeof(**texts)));
    for (size_t i = 0; i < count; ++i)
    {
        (*values)[i] = strdup((option.values.empty() ? option.texts : option.values)[i].c_str());
        // The real one translates them too.
        (*texts)[i] = strdup(qtu(qtr(option.texts[i].c_str())));
    }
    return count;
}
static bool reportsToLastFm = false;
bool config_ExistIntf(const char *) { return reportsToLastFm; }
void config_AddIntf(const char *) { reportsToLastFm = true; }
void config_RemoveIntf(const char *) { reportsToLastFm = false; }
#undef vlc_object_parent
vlc_object_t *vlc_object_parent(vlc_object_t *) { return nullptr; }
#undef config_SaveConfigFile
int config_SaveConfigFile(libvlc_int_t *) { return 0; }
void config_ResetAll(void)
{
    for (auto &[name, option] : store)
    {
        if (isString(option.item))
            config_PutPsz(name.c_str(), option.item.orig.psz);
        else
            option.item.value = option.item.orig;
    }
}
#undef var_Inherit
int var_Inherit(vlc_object_t *, const char *name, int type, vlc_value_t *value)
{
    const auto *item = config_FindConfig(name);
    if (!item)
        return VLC_ENOENT;
    if (type == VLC_VAR_BOOL)
        value->b_bool = item->value.i;
    else if (type == VLC_VAR_INTEGER)
        value->i_int = item->value.i;
    else if (type == VLC_VAR_FLOAT)
        value->f_float = item->value.f;
    else
        value->psz_string = strdup(item->value.psz ? item->value.psz : "");
    return VLC_SUCCESS;
}
#undef vlc_ml_instance_get
vlc_medialibrary_t *vlc_ml_instance_get(vlc_object_t *) { return nullptr; }

// Two modules: the core with every option, and the skins without any.
module_t *module_find(const char *name)
{
    return name == mainModule ? reinterpret_cast<module_t *>(&mainModule)
         : name == skinsModule ? reinterpret_cast<module_t *>(&skinsModule)
         : otherModules.count(name) ? reinterpret_cast<module_t *>(const_cast<std::string *>(&*otherModules.find(name))) : nullptr;
}
const char *module_get_object(const module_t *module) { return reinterpret_cast<const std::string *>(module)->c_str(); }
const char *module_get_name(const module_t *module, bool) { return module_get_object(module); }
const char *module_get_help(const module_t *) { return nullptr; }
const char *module_get_help_html(const module_t *) { return nullptr; }
bool module_provides(const module_t *, const char *) { return false; }
module_t **module_list_get(size_t *count)
{
    *count = 1;
    auto **list = static_cast<module_t **>(calloc(2, sizeof(module_t *)));
    list[0] = module_find("core");
    return list;
}
void module_list_free(module_t **list) { free(list); }
module_config_t *module_config_get(const module_t *module, unsigned *count)
{
    *count = 0;
    if (module != module_find("core"))
        return nullptr;
    auto *items = static_cast<module_config_t *>(calloc(store.size() + 1, sizeof(module_config_t)));
    items[*count].i_type = CONFIG_SUBCATEGORY;
    items[(*count)++].value.i = SUBCAT_INTERFACE_GENERAL;
    for (const auto &entry : store)
        items[(*count)++] = entry.second.item;
    return items;
}
void module_config_free(module_config_t *items) { free(items); }
}

QVLCDialog::QVLCDialog(QWindow *, qt_intf_t *intf) : p_intf(intf) {}
void QVLCTools::saveWidgetPosition(qt_intf_t *, const QString &, QWidget *) {}
bool QVLCTools::restoreWidgetPosition(qt_intf_t *, const QString &, QWidget *widget, QSize size, QPoint)
{
    widget->resize(size);
    return true;
}

namespace
{

void wait(terrikon::SettingsPreviewModel &pictures)
{
    check(QTest::qWaitFor([&] { return !pictures.busy(); }, 30000), QStringLiteral("picture in time"));
}

const std::pair<int, SettingsPage> pages[] = {{SPrefsInterface, SettingsPage::Interface}, {SPrefsAudio, SettingsPage::Audio},
    {SPrefsVideo, SettingsPage::Video}, {SPrefsSubtitles, SettingsPage::Subtitles},
    {SPrefsInputAndCodecs, SettingsPage::Input}, {SPrefsHotkeys, SettingsPage::Hotkeys}};

// Controls that this system hides and does not fill.
#ifdef _WIN32
const QSet<QString> unused {};
#else
const QSet<QString> unused {"langCombo", "hwYUVBox", "mmdevicePassthroughBox"};
#endif

void checkRows(Page &page, SettingsPage kind)
{
    auto &model = *page.model;
    // These depend on the system.
    static const QSet<QString> elsewhere {"mmdevice-audio-device", "waveout-audio-device", "alsa-audio-device",
        "oss-audio-device", "kai-audio-device", "qt-disable-volume-keys", "hangDumps", "crashDumps"};
    for (const auto &info : settingsTable(kind))
    {
        bool found = elsewhere.contains(info.control);
        for (int i = 0; i < model.count(); ++i)
            found |= !qstrcmp(model.info(i).control, info.control);
        check(found, QStringLiteral("%1 is on its page").arg(info.control));
    }

    // Nothing on the page may be left without a row.
    static const QSet<QString> actions {"toolbarEditor", "playerStyleDuplicate", "playerStyleEdit", "playerStyleImport",
        "playerStyleExport", "playerStyleDelete", "clearRecent", "assoButton", "qt_spinbox_lineedit", "ScrollLeftButton",
        "fastSeekBox", "kvaFixT23", "kvaVideoMode"};
    for (auto *widget : page.scroller()->widget()->findChildren<QWidget *>())
        if ((qobject_cast<QAbstractButton *>(widget) || qobject_cast<QComboBox *>(widget)
             || qobject_cast<QAbstractSpinBox *>(widget) || qobject_cast<QAbstractSlider *>(widget)
             || qobject_cast<QLineEdit *>(widget) || qobject_cast<QListWidget *>(widget))
            && !widget->objectName().isEmpty() && !widget->objectName().startsWith("qt_scrollarea")
            && !actions.contains(widget->objectName()) && !qobject_cast<QScrollBar *>(widget))
            check(model.indexOf(widget) >= 0, QStringLiteral("a preview for %1").arg(widget->objectName()));

    for (int i = 0; i < model.count(); ++i)
    {
        const auto &info = model.info(i);
        const QString id = QLatin1String(info.control);
        if (unused.contains(id))
            continue;
        const bool pictures = info.picture != SettingPicture::None;
        check(!model.name(i).isEmpty(), id + " has a name");
        check(model.text(i).size() > 20 && model.text(i).endsWith('.'), id + " has a sentence");
        check(!model.appliesText(i).isEmpty(), id + " says when it applies");
        check(!model.control(i)->accessibleDescription().isEmpty(), id + " is described to screen readers");
        check(model.isDefault(i), id + " starts at its default, not " + model.valueText(i, model.value(i)));

        page.split->panel()->setCurrent(i);
        const auto drawn = [&] {
            auto *panel = page.split->panel();
            if (!panel) // the setting that hides it is off
                return;
            if (!pictures)
                return;
            const auto c = model.comparison(i);
            wait(page.pictures());
            const QImage before = panel->picture(false), after = panel->picture(true);
            check(!before.isNull() && !c.before.caption.isEmpty(), id + " has a picture");
            check(!after.isNull() && !c.after.caption.isEmpty(), id + " has a second picture");
            check(c.before.chosen || c.after.chosen, id + " marks the chosen side");
            // Without the font of the example both sides fall back to the same.
            if (info.picture != SettingPicture::SubtitleFont || QFontDatabase::hasFamily(exampleFont))
                check(before != after, id + ": the pictures differ");
        };
        drawn();

        if (!model.defaultValue(i).isValid())
            continue; // a table
        // Change the setting to something else and go back.
        const auto c = model.comparison(i);
        QVariant other = c.before.value == model.defaultValue(i) ? c.after.value : c.before.value;
        QSignalSpy changed(&model, &SettingsPageModel::valueChanged);
        if (info.picture == SettingPicture::Layout)
            page.control<QAbstractButton>("classicButton")->click();
        else
            setControlValue(model.control(i), other);
        check(!model.isDefault(i), id + " can be changed");
        check(!changed.isEmpty(), id + " reports a change");
        drawn();
        model.reset(i);
        check(model.isDefault(i), id + " goes back to its default");
    }
    check(changedOptions().isEmpty(), QStringLiteral("nothing is written while trying"));
    if (kind == SettingsPage::Interface)
        check(!page.control<QAbstractButton>("menuBarCheck")->isChecked(), QStringLiteral("resetting the layout resets its options"));
}

// Changes that do not come from the main control of a setting.
void checkOtherControls(Page &page)
{
    auto *panel = page.split->panel();
    auto *reset = panel->findChild<QPushButton *>();
    const auto select = [&](const char *name) {
        panel->setCurrent(page.row(name));
        wait(page.pictures());
        return panel->picture(true);
    };

    const QImage scale = select("intfScaleFactorSpinBox");
    page.control<QSlider>("intfScaleFactorSlider")->setValue(180);
    wait(page.pictures());
    check(page.control<QSpinBox>("intfScaleFactorSpinBox")->value() == 180 && qFuzzyCompare(page.context.scale, 1.8),
          QStringLiteral("the slider scales the player"));
    check(reset->isEnabled() && panel->picture(true) != scale, QStringLiteral("the panel follows the slider of the scale"));
    reset->click();
    check(qFuzzyCompare(page.context.scale, 1.) && !reset->isEnabled(), QStringLiteral("the scale is reset"));

    // Styles can change without a click in their list.
    auto *styles = page.context.surfaceStyles();
    const auto builtin = styles->catalog().styles();
    QString error;
    check(builtin.size() > 2 && styles->save(QStringLiteral("mine"), builtin.at(1).document, &error), error);
    setControlValue(page.control("playerStyleList"), QStringLiteral("mine"));
    const QImage mine = select("playerStyleList");
    check(reset->isEnabled(), QStringLiteral("an own style is not the default"));
    check(styles->save(QStringLiteral("mine"), builtin.at(2).document, &error), error);
    check(panel->picture(true) != mine, QStringLiteral("the panel shows the edited style"));
    check(styles->remove(QStringLiteral("mine"), &error), error);
    check(!reset->isEnabled(), QStringLiteral("without the style the page is back at the default"));

    // The words for screen readers are on the first stop of the keyboard too.
    check(!page.control("intfScaleFactorSlider")->accessibleDescription().isEmpty(),
          QStringLiteral("a slider is described"));
}

// The system title bar is on by default outside Windows.
void checkLayout(const QString &name, bool titleBar)
{
    store.at("qt-titlebar").item.orig.i = titleBar;
    config_ResetAll();
    Page page;
    auto &model = *page.model;
    const int layout = page.row("modernButton");
    auto *bar = page.control<QAbstractButton>("titleBarCheckBox");
    auto *menu = page.control<QAbstractButton>("menuBarCheck");
    auto *skins = page.control<QAbstractButton>("skins");
    check(model.isDefault(layout), name + ": a new profile has the default layout");
    check(model.valueText(layout, model.defaultValue(layout)) == (titleBar ? qtr("Custom") : qtr("Modern")), name + ": its name");
    menu->setChecked(true);
    check(!model.isDefault(layout), name + ": another mixture is not the default");
    check(model.applies(layout) == SettingApplies::AfterSave, name + ": works without a restart");
    skins->click();
    check(!model.isDefault(layout) && model.applies(layout) == SettingApplies::Restart, name + ": skins need a restart");
    model.reset(layout);
    check(model.isDefault(layout) && bar->isChecked() == titleBar && !menu->isChecked() && !skins->isChecked(),
          name + ": the reset goes to the defaults");
    store.at("qt-titlebar").item.orig.i = false;
}

const char *const views[] = {"Main", "All, by module", "All, as a list"};

// Changes something in each view, and one option in two of them.
void editEverywhere(Page &page)
{
    page.press(views[0]);
    const auto turn = [&](const char *name, const QVariant &value) {
        setControlValue(page.model->control(page.row(name)), value);
    };
    turn("pointingCursor", false);
    turn("pipOnMinimizeVideo", false);
    turn("pipOnMinimizeMusic", false);
    turn("pipOnMinimizeMusic", true);
    turn("diagnosticsJournal", true);
    turn("qt-window-transparency", 90);
    turn("qt-window-blur-type", 2);
    turn("qt-seek-hints", false);
    turn("playerTransparencySpin", 40);
    turn("accentColorMode", 1);

    page.press(views[1]);
    auto *tree = page.dialog->findChild<PrefsTree *>();
    tree->setCurrentItem(tree->topLevelItem(0));
    bool found = false;
    for (auto *panel : page.dialog->findChildren<AdvPrefsPanel *>())
        for (auto *box : panel->findChildren<QCheckBox *>())
            if (box->text() == QLatin1String("qt-pip-rounded"))
            {
                box->click();
                found = true;
            }
    check(found, QStringLiteral("an option in the tree"));

    page.press(views[2]);
    auto *list = page.dialog->findChild<ExpertPrefsTable *>()->myModel();
    for (int i = 0; i < list->rowCount(); ++i)
    {
        auto *option = list->itemAt(i)->getConfig();
        if (!qstrcmp(option->psz_name, "qt-back-to-pip"))
            list->toggleBoolean(list->index(i, 0));
        else if (!qstrcmp(option->psz_name, "qt-player-transparency"))
            option->value.i = 60;
    }
}

void checkSave()
{
    auto &journal = terrikon::Diagnostics::instance()->journal;
    for (const char *view : views)
    {
        const QString at = QStringLiteral("saved from \"%1\": ").arg(view);
        Page page;
        page.dialog->show();
        editEverywhere(page);
        page.press(view);
        check(changedOptions().isEmpty() && !page.context.writes && !journal, at + "nothing is written before");
        check(page.context.windowLook && qFuzzyCompare(page.context.windowLook->transparency, .9)
              && page.context.windowLook->blurType == 2, at + "the window shows its transparency");
        page.press("&Save");
        check(!page.dialog, at + "the dialog closes");
        check(changedOptions() == QStringList({"qt-accent-color", "qt-back-to-pip", "qt-pip-rounded",
              "qt-player-transparency", "qt-seek-hints", "qt-window-blur-type", "qt-window-transparency"}),
              at + "all edits and nothing else, not " + changedOptions().join(' '));
        check(qFuzzyCompare(config_GetFloat("qt-window-transparency"), .9f), at + "the value");
        check(page.context.writes == 2 && !page.context.hand && !page.context.video && journal,
              at + "what is not an option");
        check(config_GetInt("qt-player-transparency") == (view == views[0] ? 40 : 60), at + "the view on screen wins");
        check(!page.context.windowLook, at + "the window uses the stored values");
    }

    Page page;
    page.dialog->show();
    editEverywhere(page);
    page.press(views[0]);
    page.control<QSlider>("intfScaleFactorSlider")->setValue(150);
    page.press("&Cancel");
    check(!page.dialog, QStringLiteral("Cancel closes the dialog"));
    check(changedOptions().isEmpty(), QStringLiteral("Cancel stores nothing, not ") + changedOptions().join(' '));
    check(!page.context.writes && !journal, QStringLiteral("Cancel changes nothing else"));
    check(!page.context.windowLook && !page.context.appearance, QStringLiteral("Cancel ends the live previews"));
    check(qFuzzyCompare(page.context.scale, 1.), QStringLiteral("Cancel puts the scale back"));
}

// What the pages show for a new profile and for values from elsewhere.
void checkShownValues()
{
    {
        Page page;
#ifdef _WIN32
        check(page.control<QComboBox>("langCombo")->itemText(0) == qtr("Auto"), QStringLiteral("the automatic language is translated"));
#endif
        page.open(SPrefsAudio);
        for (const auto *list : page.panel->findChildren<QComboBox *>())
            check(!list->isVisibleTo(page.panel) || list->count(), "an empty list on the audio page: " + list->objectName());
        page.open(SPrefsHotkeys);
        for (const auto *label : page.panel->findChildren<QLabel *>())
            check(label->text() != qtr("Search"), QStringLiteral("the search field says so itself"));
    }
    {
        Page page(SPrefsInputAndCodecs);
        check(page.control<QComboBox>("cachingCombo")->currentText() == qtr("Normal"), QStringLiteral("normal caching"));
        for (const char *name : {"presetBox", "tuneBox"})
            check(page.control<QComboBox>(name)->currentText() == qtr("Default"), QStringLiteral("no value for %1").arg(name));
        check(page.control<QComboBox>("profileBox")->currentText() == "high", QStringLiteral("the profile"));
        page.control<QComboBox>("cachingCombo")->setCurrentIndex(4);
        page.control<QComboBox>("presetBox")->setCurrentText("ultrafast");
        page.press("&Save");
        check(changedOptions() == QStringList({"disc-caching", "file-caching", "live-caching", "network-caching", "sout-x264-preset"})
              && config_GetInt("file-caching") > 1000 && config_GetInt("live-caching") == 500,
              "high latency and a preset, not " + changedOptions().join(' '));
        check(Page(SPrefsInputAndCodecs).control<QComboBox>("cachingCombo")->currentIndex() == 4, QStringLiteral("high latency is kept"));
    }
    config_PutInt("freetype-outline-thickness", 3);
    {
        Page page(SPrefsSubtitles);
        check(page.control<QComboBox>("effect")->currentText() == "3", QStringLiteral("an outline set in the player"));
        check(page.control<QSpinBox>("fontSize")->value() == 100, QStringLiteral("the size of the text"));
        page.model->reset(page.row("effect"));
        check(page.model->isDefault(page.row("effect")), QStringLiteral("the usual outline"));
    }
    config_ResetAll();
}

// A change on each page: Save writes these and nothing else.
void checkPages()
{
    const auto change = [](Page &page) {
        const auto turn = [&page](int category, const char *name, const QVariant &value) {
            page.open(category);
            setControlValue(page.control(name), value);
        };
        turn(SPrefsAudio, "autoscaleBox", false);
        turn(SPrefsAudio, "lastfm", true);
        turn(SPrefsVideo, "snapshotsPrefix", "film-");
        turn(SPrefsSubtitles, "fontColor", 0xFFFF00);
        turn(SPrefsSubtitles, "fontSize", 150);
        turn(SPrefsInputAndCodecs, "live555TransportRTSP_TCPRadio", true);
        turn(SPrefsHotkeys, "hotkeys-y-wheel-mode", 2);
    };
    {
        Page page;
        for (const auto &[category, kind] : pages)
            page.open(category);
        page.press("&Save");
        check(changedOptions().isEmpty(), "looking at the pages stores nothing, not " + changedOptions().join(' '));
    }
    {
        Page page;
        change(page);
        check(changedOptions().isEmpty() && !reportsToLastFm, QStringLiteral("nothing is written before Save"));
        page.press("&Cancel");
        check(changedOptions().isEmpty() && !reportsToLastFm, QStringLiteral("Cancel on all pages"));
    }
    {
        // One switch for the preview on all pages, also on those opened later.
        Page page;
        page.open(SPrefsAudio);
        page.control<QAbstractButton>("settingsPreview")->click();
        check(!page.split->panel(), QStringLiteral("no panel here"));
        for (const auto &[category, kind] : pages)
        {
            page.dialog->findChild<SPrefsCatList *>()->switchPanel(category);
            for (auto *split : page.dialog->findChildren<SettingsSplit *>())
                check(!split->panel(), QStringLiteral("no panel on any page"));
        }
    }
    Page page;
    change(page);
    page.press("&Save");
    check(changedOptions() == QStringList({"audio-time-stretch", "freetype-color", "hotkeys-y-wheel-mode", "rtsp-tcp",
          "snapshot-prefix", "sub-text-scale"}) && reportsToLastFm, "one edit of each, not " + changedOptions().join(' '));
    check(config_GetInt("freetype-color") == 0xFFFF00 && config_GetInt("sub-text-scale") == 150, QStringLiteral("their values"));
    reportsToLastFm = false;
}

// The boxes for memory snapshots exist on Windows only.
#ifdef _WIN32
void checkDumps()
{
    auto &diagnostics = *terrikon::Diagnostics::instance();
    {
        Page page;
        auto *hangs = page.control<QAbstractButton>("hangDumps"), *crashes = page.control<QAbstractButton>("crashDumps");
        check(hangs->isChecked() && !hangs->isEnabled(), QStringLiteral("hangs are watched with the journal only"));
        page.control<QAbstractButton>("diagnosticsJournal")->setChecked(true);
        check(hangs->isEnabled() && crashes->isEnabled(), QStringLiteral("both can be changed"));
        hangs->click();
        crashes->click();
        check(diagnostics.hangs && *diagnostics.crashes, QStringLiteral("dumps change on Save only"));
        page.press("&Save");
        check(!diagnostics.hangs && !*diagnostics.crashes, QStringLiteral("dumps are off"));
    }
    {
        Page page;
        diagnostics.readOnly = true;
        page.control<QAbstractButton>("crashDumps")->click();
        QString message;
        QTimer::singleShot(0, [&message] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            {
                message = box->text();
                box->accept();
            }
        });
        page.press("&Save");
        check(!message.isEmpty() && *diagnostics.crashes, QStringLiteral("a failure is shown"));
    }
    Page page(SPrefsInterface, false);
    check(!page.control("crashDumps")->isEnabled() && !page.control<QLabel>("crashDumpsProblem")->text().isEmpty(),
          QStringLiteral("an unknown choice is explained"));
}
#endif

// All pages share the model that draws some of the pictures. Whatever is asked
// for in between, a panel shows the pictures of its own setting.
void checkSharedPictures()
{
    const std::pair<int, const char *> settings[] = {{SPrefsSubtitles, "fontColor"}, {SPrefsSubtitles, "OSDTitlePos"},
        {SPrefsSubtitles, "fontSize"}, {SPrefsInterface, "intfScaleFactorSpinBox"},
        {SPrefsInterface, "colorSchemeComboBox"}, {SPrefsInterface, "qt-visualizer-audio-analysis"}};
    Page page;
    page.dialog->show();
    QTest::qWait(50);
    const auto select = [&page](const std::pair<int, const char *> &setting) {
        page.open(setting.first);
        page.split->panel()->setCurrent(page.row(setting.second));
        return page.split->panel();
    };
    std::vector<QImage> expected;
    for (const auto &setting : settings)
    {
        auto *panel = select(setting);
        wait(page.pictures());
        expected.push_back(panel->picture(true));
        check(!expected.back().isNull(), QStringLiteral("%1 has a picture").arg(setting.second));
        for (size_t i = 0; i + 1 < expected.size(); ++i)
            check(expected[i] != expected.back(), QStringLiteral("%1 has its own picture").arg(setting.second));
    }
    const auto shows = [&](size_t i, const char *when) {
        wait(page.pictures());
        check(page.split->panel()->picture(true) == expected[i],
              QStringLiteral("%1 shows its own picture %2").arg(settings[i].second, when));
    };

    // Another page asks while this one waits, and the first comes back.
    for (size_t first = 0; first < std::size(settings); ++first)
        for (size_t second = 0; second < std::size(settings); ++second)
        {
            if (settings[first].first == settings[second].first)
                continue;
            auto *panel = select(settings[first]);
            select(settings[second]);
            shows(second, "on the page opened last");
            check(panel->picture(true) != expected[second], QStringLiteral("a page takes no picture of another"));
            page.open(settings[first].first);
            shows(first, "after coming back");
            page.open(settings[second].first);
            shows(second, "after the other page has drawn");
        }

    // Quickly through the settings and pages, without time for an answer.
    for (int round = 0; round < 3; ++round)
        for (const auto &setting : settings)
            select(setting);
    shows(std::size(settings) - 1, "after switching quickly");
    auto *panel = select(settings[3]);
    check(panel->picture(true).isNull(), QStringLiteral("no picture of the setting before while waiting"));
    shows(3, "in the end");

    // A page behind this one changes, or needs no picture: this one goes on.
    select(settings[0]);
    auto *hidden = page.split->panel();
    auto *hiddenModel = page.model;
    const int text = page.row("preferredLanguage"), other = page.row("fontSize");
    select(settings[4]);
    hidden->setCurrent(other);
    hidden->setCurrent(text);
    shows(4, "while a hidden page changes");
    select(settings[4]);
    hiddenModel->reset(other);
    shows(4, "while a hidden setting is reset");

    // The setting changes while its page or the dialog is hidden, before and
    // after the answer to what was asked for last.
    for (const bool answered : {true, false})
        for (const bool wholeDialog : {true, false})
        {
            select(settings[1]);
            select(settings[0]);
            auto *color = page.control("fontColor");
            auto *colorPanel = page.split->panel();
            const auto fresh = [&](int value) {
                setControlValue(color, value);
                wait(page.pictures());
                return colorPanel->picture(true);
            };
            const QImage green = fresh(0x00FF00), red = fresh(0xFF0000);
            check(green != red, QStringLiteral("two colors differ"));
            setControlValue(color, 0x0000FF);
            if (answered)
                wait(page.pictures());
            const auto hide = [&](bool on) {
                if (wholeDialog)
                    page.dialog->setVisible(!on);
                else
                    page.open(on ? SPrefsAudio : SPrefsSubtitles);
            };
            hide(true);
            setControlValue(color, 0x00FF00);
            wait(page.pictures());
            QTest::qWait(50); // for an answer that is still on its way
            hide(false);
            const QImage first = colorPanel->picture(true);
            check(first.isNull() || first == green, QStringLiteral("no old picture when the page is back"));
            wait(page.pictures());
            check(colorPanel->picture(true) == green, QStringLiteral("the picture of the color chosen while hidden"));
            page.model->reset(page.row("fontColor"));
        }

    // Without the panel, and without the dialog, before the answer.
    select(settings[5]);
    auto *shown = page.control<QAbstractButton>("settingsPreview");
    shown->click();
    shown->click();
    select(settings[5]);
    shows(5, "after the panel was gone");
    for (const auto &setting : settings)
    {
        Page closing;
        closing.dialog->show();
        closing.open(setting.first);
        closing.split->panel()->setCurrent(closing.row(setting.second));
        check(closing.pictures().busy(), QStringLiteral("closed while a picture is pending"));
        delete closing.dialog;
        QTest::qWait(20);
    }
}

void checkPanel(Page &page)
{
    auto *panel = page.split->panel();
    page.dialog->resize(1100, 800);
    page.dialog->activateWindow();
    QApplication::processEvents();
    check(page.split->placement() == SettingsSplit::Right, QStringLiteral("the panel is on the right"));

    const int seek = page.row("qt-edge-double-click-seek");
    page.model->control(seek)->setFocus();
    check(panel->current() == seek, QStringLiteral("the panel follows the keyboard"));
    const auto enter = [](QWidget *widget) {
        QEnterEvent event({1, 1}, {1, 1}, {1, 1});
        QApplication::sendEvent(widget, &event);
        QTest::qWait(200);
    };
    enter(page.control("playPauseBox"));
    check(panel->current() == seek, QStringLiteral("a resting pointer does not take the panel"));
    QCursor::setPos(QCursor::pos() + QPoint(7, 5));
    QTest::qWait(200); // for the events of the real pointer
    enter(page.control("accentColorLabel"));
    check(panel->current() == page.row("accentColorMode"),
          QStringLiteral("the panel follows the pointer, not %1").arg(page.model->name(panel->current())));
    wait(page.pictures());
    check(!panel->picture(false).isNull() && panel->picture(false) != panel->picture(true),
          QStringLiteral("the panel shows the pictures of the accent"));

    // The button resets this setting only.
    auto *reset = panel->findChild<QPushButton *>();
    auto *accent = page.control<QComboBox>("accentColorMode");
    auto *embed = page.control<QAbstractButton>("embedVideo");
    embed->setChecked(false);
    check(!reset->isEnabled(), QStringLiteral("nothing to reset"));
    accent->setCurrentIndex(1);
    check(reset->isEnabled(), QStringLiteral("a change can be reset"));
    reset->setFocus();
    QTest::keyClick(reset, Qt::Key_Space);
    check(accent->currentIndex() == 0 && !reset->isEnabled() && !embed->isChecked(),
          QStringLiteral("the button resets one setting"));
    check(accent->hasFocus(), QStringLiteral("the focus goes to the setting"));
    embed->setChecked(true);

    // Other sizes, and no panel at all.
    page.split->resize(560, 700);
    check(page.split->placement() == SettingsSplit::Below, QStringLiteral("a narrow page has it below"));
    page.split->resize(560, 15 * page.split->fontMetrics().height());
    check(page.split->placement() == SettingsSplit::Folded, QStringLiteral("a small page folds it"));
    auto *shown = page.control<QAbstractButton>("settingsPreview");
    shown->click();
    check(!page.split->panel() && page.scroller()->size() == page.split->size(),
          QStringLiteral("without a panel the settings get the room"));
    enter(page.control("playPauseBox")); // the filters are gone with the panel
    shown->click();
    check(page.split->panel(), QStringLiteral("the panel comes back"));
}

// Translations for screenshots.
class PoTranslator : public QTranslator
{
public:
    explicit PoTranslator(const QStringList &files)
    {
        static const QRegularExpression entry(
            QStringLiteral("(?:^|\\n)msgid ((?:\"[^\\n]*\"\\n)+)msgstr ((?:\"[^\\n]*\"(?:\\n|$))+)"));
        static const QRegularExpression quoted(QStringLiteral("\"(.*)\"(?:\\n|$)"));
        const auto join = [](const QString &lines) {
            QString text;
            for (auto it = quoted.globalMatch(lines); it.hasNext();)
                text += it.next().captured(1);
            return text.replace("\\n", "\n").replace("\\\"", "\"").toUtf8();
        };
        for (const QString &file : files)
            for (auto it = entry.globalMatch(read(file)); it.hasNext();)
            {
                const auto match = it.next();
                if (const auto text = join(match.captured(2)); !text.isEmpty())
                    m_texts.insert(join(match.captured(1)), QString::fromUtf8(text));
            }
    }
    QString translate(const char *, const char *text, const char *, int) const override
    {
        return m_texts.value(text);
    }
    bool isEmpty() const override { return false; }

private:
    QHash<QByteArray, QString> m_texts;
};

void setColors(const QString &colors)
{
    QPalette p;
    const auto set = [&p](QPalette::ColorRole role, QRgb color) { p.setColor(role, QColor(color)); };
    const bool contrast = colors == "contrast", dark = colors != "light";
    const QRgb text = dark ? 0xffffff : 0x1a1a1a;
    set(QPalette::Window, contrast ? 0x000000 : dark ? 0x202020 : 0xf3f3f3);
    set(QPalette::Base, contrast ? 0x000000 : dark ? 0x2b2b2b : 0xffffff);
    set(QPalette::AlternateBase, contrast ? 0x000000 : dark ? 0x303030 : 0xf0f0f0);
    set(QPalette::Button, contrast ? 0x000000 : dark ? 0x3a3a3a : 0xe9e9e9);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        set(role, text);
    set(QPalette::Highlight, contrast ? 0x1aebff : dark ? 0x60a5e8 : 0x0067c0);
    set(QPalette::HighlightedText, contrast || dark ? 0x000000 : 0xffffff);
    p.setColor(QPalette::Disabled, QPalette::WindowText, contrast ? QColor(0x3ff23f) : QColor(0x808080));
    p.setColor(QPalette::Disabled, QPalette::Text, contrast ? QColor(0x3ff23f) : QColor(0x808080));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, contrast ? QColor(0x3ff23f) : QColor(0x808080));
    QApplication::setPalette(p);
}

void shots(const QString &output, const QString &prefix)
{
    QDir().mkpath(output);
    const auto shot = [&](const QString &name, const QString &colors, QSize size, const char *control,
                          int category = SPrefsInterface) {
        setColors(colors);
        Page page(category);
        page.dialog->show();
        QTest::qWait(50); // the dialog fits itself to the screen first
        page.dialog->resize(size);
        const int row = page.row(control);
        page.model->control(row)->setFocus();
        page.split->panel()->setCurrent(row);
        QTest::qWait(50);
        page.scroller()->ensureWidgetVisible(page.model->control(row), 0, 120);
        wait(page.pictures());
        QTest::qWait(50);
        check(page.dialog->grab().save(output + '/' + prefix + name + ".png"), name);
        std::printf("%s%s: placement %d, dialog %dx%d\n", qPrintable(prefix), qPrintable(name),
                    int(page.split->placement()), page.dialog->width(), page.dialog->height());
    };
    const QSize small(1024, 728), large(1920, 1040), usual(1040, 760);
    for (const QString &colors : {QStringLiteral("light"), QStringLiteral("dark"), QStringLiteral("contrast")})
    {
        shot("1024x768-" + colors, colors, small, "qt-hold-speed");
        shot("1920x1080-" + colors, colors, large, "playerStyleList");
        shot("usual-" + colors, colors, usual, "qt-window-transparency");
    }
    shot("scheme", "light", usual, "colorSchemeComboBox");
    shot("low", "dark", {960, 480}, "qt-next-video-card");
    shot("narrow", "light", {620, 728}, "queueFolderNeighbors");
    shot("tiny", "light", {512, 344}, "queueFolderNeighbors");
#ifdef _WIN32
    const char *const diagnostics = "crashDumps";
#else
    const char *const diagnostics = "diagnosticsJournal";
#endif
    const struct { const char *name; int category; const char *control; } others[] = {
        {"interface", SPrefsInterface, diagnostics}, {"audio", SPrefsAudio, "autoscaleBox"},
        {"video", SPrefsVideo, "deinterlaceBox"}, {"subtitles", SPrefsSubtitles, "fontSize"},
        {"input", SPrefsInputAndCodecs, "loopFilterBox"}, {"hotkeys", SPrefsHotkeys, "hotkeys-y-wheel-mode"}};
    for (const auto &other : others)
        for (const QString &colors : {QStringLiteral("light"), QStringLiteral("dark")})
            shot(QStringLiteral("page-%1-%2").arg(other.name, colors), colors, usual, other.control, other.category);

    // All pictures on one sheet.
    for (const auto &[category, kind] : pages)
    for (const QString &colors : {QStringLiteral("light"), QStringLiteral("dark")})
    {
        setColors(colors);
        Page page(category);
        page.dialog->show(); // a hidden page asks for no pictures
        QTest::qWait(50);
        constexpr int w = 256, h = 144, columns = 6;
        const int rows = (page.model->count() + columns / 2 - 1) / (columns / 2);
        QImage sheet(columns * (w + 8), rows * (h + 26), QImage::Format_RGB32);
        sheet.fill(page.panel->palette().color(QPalette::Window));
        QPainter painter(&sheet);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setPen(page.panel->palette().color(QPalette::WindowText));
        for (int i = 0; i < page.model->count(); ++i)
        {
            if (unused.contains(QLatin1String(page.model->info(i).control)))
                continue;
            const auto c = page.model->comparison(i);
            const QPoint at((i % (columns / 2)) * 2 * (w + 8), i / (columns / 2) * (h + 26));
            page.split->panel()->setCurrent(i);
            wait(page.pictures());
            if (page.model->info(i).picture == SettingPicture::None)
            {
                painter.drawText(QRect(at, QSize(2 * w, h)), Qt::AlignCenter | Qt::TextWordWrap, page.model->name(i) + '\n' + page.model->text(i));
                continue;
            }
            const QImage before = page.split->panel()->picture(false), after = page.split->panel()->picture(true);
            painter.drawImage(QRect(at, QSize(w, h)), before);
            painter.drawImage(QRect(at + QPoint(w + 4, 0), QSize(w, h)), after);
            painter.drawText(QRect(at + QPoint(0, h), QSize(2 * w, 22)), Qt::AlignLeft | Qt::AlignVCenter,
                             page.model->name(i) + " [" + c.before.caption + " | " + c.after.caption + ']');
        }
        painter.end();
        sheet.save(output + '/' + prefix + "sheet-" + QString::number(category) + '-' + colors + ".png");
    }
}

}

int main(int argc, char **argv)
{
    // Read here because Wine does not pass QT_ variables on.
    for (int i = 1; i + 1 < argc; ++i)
        if (!qstrcmp(argv[i], "--scale"))
            qputenv("QT_SCALE_FACTOR", argv[i + 1]);
    QApplication app(argc, argv);
    QApplication::setStyle(QStringLiteral("Fusion"));
    QCommandLineParser arguments;
    arguments.addOptions({{"shots", "folder for screenshots", "folder"}, {"prefix", "of their names", "text"},
                          {"font", "font file", "file"}, {"po", "translation", "file"},
                          {"scale", "of the screen", "factor"}, {"resources", "of the interface", "file"}});
    arguments.addPositionalArgument("repo", "source tree");
    arguments.process(app);
    check(arguments.positionalArguments().size() == 1, QStringLiteral("the source tree is given"));
    const QString repo = arguments.positionalArguments().first();
    for (const QString &file : arguments.values("resources"))
        check(QResource::registerResource(file), file);
    app.setProperty("initialStyle", app.style()->name());
    // The first one is for the interface, the others can be chosen in it.
    const QStringList fonts = arguments.values("font");
    for (const QString &file : fonts)
    {
        const int id = QFontDatabase::addApplicationFont(file);
        check(id >= 0, file);
        if (file == fonts.first())
            QApplication::setFont(QFont(QFontDatabase::applicationFontFamilies(id).value(0), 9));
    }
    PoTranslator translator(arguments.values("po"));
    if (arguments.isSet("po"))
        QCoreApplication::installTranslator(&translator);

    const auto defaults = declaredDefaults(repo);
    for (const auto &[category, kind] : pages)
        for (const auto &info : settingsTable(kind))
            check(!info.option || defaults.contains(QLatin1String(info.option)),
                  QStringLiteral("the option %1 exists").arg(info.option));

    fillStore(defaults);
    if (arguments.isSet("shots"))
    {
        shots(arguments.value("shots"), arguments.value("prefix"));
        return 0;
    }
    int count = 0;
    for (const auto &[category, kind] : pages)
    {
        Page page(category);
        count += page.model->count();
        page.dialog->show();
        checkRows(page, kind);
        if (kind == SettingsPage::Interface)
        {
            checkOtherControls(page);
            checkPanel(page);
        }
    }
    checkSharedPictures();
    checkShownValues();
    checkPages();
#ifdef _WIN32
    checkDumps();
#endif
    checkLayout(QStringLiteral("Windows"), false);
    checkLayout(QStringLiteral("elsewhere"), true);
    checkSave();
    std::printf("%d settings: pictures, texts, resets, the panel, Save and Cancel passed\n", count);
}
