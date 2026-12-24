// SPDX-License-Identifier: GPL-2.0-or-later
// Builds the Interface page of Preferences from its real form and rows, with
// the defaults written in the sources, and checks the previews beside it.

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "ui_sprefs_interface.h"
#include "dialogs/preferences/interface_additions.hpp"
#include "dialogs/preferences/settings_page_model.hpp"
#include "dialogs/preferences/settings_preview_panel.hpp"
#include "style/surface_style.hpp"
#include "terrikon/compatibility.hpp"
#include "terrikon/settings_preview.hpp"

#include <QApplication>
#include <QButtonGroup>
#include <QCommandLineParser>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEnterEvent>
#include <QFile>
#include <QFontDatabase>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalSpy>
#include <QStyleFactory>
#include <QStyleHints>
#include <QTest>
#include <QToolButton>
#include <QTranslator>

#include <cstdio>
#include <cstdlib>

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

// The options and their defaults, as declared in the sources.
QHash<QString, QVariant> declaredDefaults(const QString &repo)
{
    QHash<QString, QVariant> result;
    QString code = read(repo + "/modules/gui/qt/qt.cpp") + read(repo + "/src/libvlc-module.c")
                 + read(repo + "/modules/gui/skins2/src/skin_main.cpp");
    static const QRegularExpression define(QStringLiteral("#define (TERRIKON_COMPAT_\\w+_OPT) (\"[^\"]+\")"));
    for (auto it = define.globalMatch(read(repo + "/include/vlc_terrikon_compat.h")); it.hasNext();)
    {
        const auto match = it.next();
        code.replace(QRegularExpression(match.captured(1) + QStringLiteral("\\b")), match.captured(2));
    }
    static const QRegularExpression option(QStringLiteral(
        "add_(bool|integer|float|string|loadfile|integer_with_range|float_with_range)\\s*\\(\\s*\"([^\"]+)\"\\s*(?:/\\*.*?\\*/)?,\\s*([^,]+),"));
    for (auto it = option.globalMatch(code); it.hasNext();)
    {
        const auto match = it.next();
        const QString type = match.captured(1), value = match.captured(3).trimmed();
        QVariant parsed;
        if (type == QLatin1String("bool"))
            parsed = qlonglong(value == QLatin1String("true"));
        else if (type.startsWith(QLatin1String("float")))
            parsed = value.toDouble();
        else if (type.startsWith(QLatin1String("integer")))
            parsed = value == QLatin1String("NOTIFICATION_MINIMIZED") ? 1
                   : value == QLatin1String("MainCtx::RAISE_VIDEO") ? 1
                   : value == QLatin1String("VLC_PLAYER_RESTORE_PLAYBACK_POS_ASK") ? 1 : value.toLongLong();
        else
            parsed = value == QLatin1String("NULL") ? QString() : QString(value).remove(QLatin1Char('"'));
        result.insert(match.captured(2), parsed);
    }
    for (const auto &aid : terrikon::playerAids)
        result.insert(QLatin1String(aid.option), qlonglong(aid.defaultEnabled));
    return result;
}

// Stands in for MainCtx and counts what is written.
struct Context
{
    int writes = 0;
    double side = .55, area = 0, messages = .82, menus = 1;
    int kind = 0, blur = 16;
    bool unfocused = false, video = true, music = true, hand = true;

    double windowTransparency() const { return side; }
    double windowContentTransparency() const { return area; }
    int windowBlurType() const { return kind; }
    int windowBlur() const { return blur; }
    bool windowTransparentUnfocused() const { return unfocused; }
    bool pipOnMinimizeVideo() const { return video; }
    bool pipOnMinimizeMusic() const { return music; }
    bool isPointingCursor() const { return hand; }
    double overlayOpacity() const { return messages; }
    double panelOpacity() const { return menus; }
    void setOverlayOpacity(double v) { messages = v; ++writes; }
    void setPanelOpacity(double v) { menus = v; ++writes; }
    void setWindowTransparency(double v) { side = v; ++writes; }
    void setWindowContentTransparency(double v) { area = v; ++writes; }
    void setWindowBlurType(int v) { kind = v; ++writes; }
    void setWindowBlur(int v) { blur = v; ++writes; }
    void setWindowTransparentUnfocused(bool v) { unfocused = v; ++writes; }
    void setPipOnMinimizeVideo(bool v) { video = v; ++writes; }
    void setPipOnMinimizeMusic(bool v) { music = v; ++writes; }
    void setPointingCursor(bool v) { hand = v; ++writes; }
};

struct Page : QWidget
{
    Ui::SPrefsInterface ui;
    Context context;
    DraftSettings drafts;
    SurfaceStyleCatalog styles;
    QScrollArea *scroller;
    SettingsPageModel *model;
    SettingsSplit *split;

    Page(const QString &repo, const QHash<QString, QVariant> &defaults)
    {
        auto *panel = new QWidget;
        ui.setupUi(panel);
        reflowInterface(ui, *panel);
        const auto bind = [&](const char *option, QAbstractButton *box) {
            check(defaults.contains(QLatin1String(option)), QStringLiteral("option %1").arg(option));
            box->setChecked(defaults.value(QLatin1String(option)).toBool());
        };
        addPlayerLook(*panel, &context, drafts, bind, [](const char *, QLabel *, QComboBox *combo) {
            for (const auto &[text, data] : {std::pair{"Smooth line", "curve"}, {"Thin columns", "bars"},
                 {"Mirrored", "mirror"}, {"Above and below the bar (two tracks)", "split"}, {"Off", "off"}})
                combo->addItem(qtr(text), data);
        });
        addAids(*panel, qtr("Gestures and hints"), false, bind);
        addAids(*panel, qtr("Playback and library aids"), true, bind);
        fillCombos();

        const QDir folder(repo + "/modules/gui/qt/style/surfaces");
        for (const QString &name : folder.entryList({QStringLiteral("*.json")}))
            styles.addFile(name.chopped(5), read(folder.filePath(name)).toUtf8(), true, name);
        styles.resolve();
        auto *list = ui.playerStyleList;
        list->setViewMode(QListView::IconMode);
        list->setWrapping(true);
        list->setResizeMode(QListView::Adjust);
        list->setIconSize({136, 84});
        list->setGridSize({152, 120});
        list->setMinimumHeight(250);
        for (const auto &style : styles.styles())
        {
            auto *item = new QListWidgetItem(QIcon(QPixmap::fromImage(SettingPictures::paint(
                SettingPicture::PlayerStyle, style.id, pictureContext(), {136, 84}))), style.name(), list);
            item->setData(Qt::UserRole, style.id);
        }
        setControlValue(list, SurfaceStyleCatalog::defaultId());
        fitStyleCards(*list);

        auto *grid = qobject_cast<QGridLayout *>(ui.intfScaleFactorSlider->parentWidget()->layout());
        int row, col, spinCol, rows, columns;
        grid->getItemPosition(grid->indexOf(ui.intfScaleFactorSlider), &row, &col, &rows, &columns);
        grid->getItemPosition(grid->indexOf(ui.intfScaleFactorSpinBox), &row, &spinCol, &rows, &columns);
        addWindowLook(*grid, col, spinCol, &context, drafts);

        // Rows whose text depends on the running player.
        auto *journal = new PrefsWrapCheckBox(qtr("Keep a local diagnostics journal"), panel);
        journal->setObjectName(QStringLiteral("diagnosticsJournal"));
        addToPage(*panel, journal);
        for (const auto &rule : terrikon::compatibilityRules)
        {
            auto *choice = new QComboBox(panel);
            choice->setObjectName(QLatin1String(rule.option));
            choice->setAccessibleName(QLatin1String(rule.id));
            choice->addItem(qtr("Automatic"), 1);
            choice->addItem(qtr("Do not apply workaround"), 0);
            addToPage(*panel, choice);
        }
        addWindowBehavior(*panel, &context, drafts);
        markParts(ui);

        scroller = new QScrollArea;
        scroller->setWidget(panel);
        scroller->setWidgetResizable(true);
        scroller->setFrameStyle(QFrame::NoFrame);
        auto *shown = new PrefsWrapCheckBox(qtr("Show a preview of each setting"), this);
        shown->setObjectName(QStringLiteral("settingsPreview"));
        shown->setChecked(true);
        split = new SettingsSplit(scroller, this);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(3, 3, 3, 3);
        layout->addWidget(shown);
        layout->addWidget(split, 1);
        model = new SettingsPageModel(this, [defaults](const char *option) {
            return defaults.value(QLatin1String(option));
        }, this);
        // Bring every control to its default, as a fresh profile has it.
        for (int i = 0; i < model->count(); ++i)
            model->reset(i);
    }

    PictureContext pictureContext()
    {
        PictureContext result;
        result.palette = palette();
        result.style = [this](const QString &id) { return styles.find(id); };
        result.playerStyle = controlValue(ui.playerStyleList).toString();
        result.playerTransparency = ui.playerTransparencySpin->value();
        result.playerBlur = ui.playerBlurCheck->isChecked();
        return result;
    }

    void fillCombos()
    {
        const auto fill = [](QComboBox *combo, const QList<std::pair<QString, QVariant>> &items) {
            for (const auto &[text, data] : items)
                combo->addItem(text, data);
        };
        fill(ui.langCombo, {{QStringLiteral("Auto"), "auto"}, {QStringLiteral("American English"), "en"},
                            {QStringLiteral("Русский"), "ru"}});
        fill(ui.notificationCombo, {{qtr("Never"), 0}, {qtr("When minimized"), 1}, {qtr("Always"), 2}});
        fill(ui.autoRaiseComboBox, {{qtr("Never"), 0}, {qtr("Video"), 1}, {qtr("Audio"), 2}, {qtr("Audio/Video"), 3}});
        fill(ui.continuePlaybackComboBox, {{qtr("Never"), 0}, {qtr("Ask"), 1}, {qtr("Always"), 2}});
        fill(ui.stylesCombo, {{qtr("System's default (%1)").arg("windows11"), "windows11"}});
        ui.stylesCombo->insertSeparator(1);
        fill(ui.stylesCombo, {{"windows11", "windows11"}, {"windowsvista", "windowsvista"}, {"Fusion", "Fusion"}});
        fill(ui.accentColorMode, {{qtr("Monochrome"), "mono"}, {qtr("Terrikon orange"), "default"},
                                  {qtr("System accent"), "system"}, {qtr("Custom"), "custom"}});
        ui.accentColorButton->setText(QStringLiteral("#4C8FF0"));
        ui.colorSchemeComboBox->addItems({qtr("System"), qtr("Day"), qtr("Night")});
        ui.intfScaleFactorSpinBox->setRange(30, 300);
        ui.intfScaleFactorSlider->setRange(30, 300);
        connect(ui.intfScaleFactorSpinBox, &QSpinBox::valueChanged, ui.intfScaleFactorSlider, &QSlider::setValue);
        ui.playerTransparencySpin->setRange(0, 100);
        ui.updatesDays->setRange(0, 180);
        ui.styleStackedWidget->setCurrentIndex(0);
        // What the page does when a layout is clicked.
        auto *group = new QButtonGroup(this);
        group->addButton(ui.modernButton, 0);
        group->addButton(ui.classicButton, 1);
        connect(group, &QButtonGroup::idClicked, this, [this](int id) {
            for (auto *box : {ui.menuBarCheck, ui.titleBarCheckBox, ui.pinVideoControlsCheckbox})
                box->setChecked(id == 1);
        });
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

void wait(terrikon::SettingsPreviewModel &pictures)
{
    check(QTest::qWaitFor([&] { return !pictures.busy(); }, 5000), QStringLiteral("picture in time"));
}

void checkRows(Page &page, terrikon::SettingsPreviewModel &pictures)
{
    auto &model = *page.model;
    check(model.count() == int(settingsTable().size()),
          QStringLiteral("%1 of %2 settings on the page").arg(model.count()).arg(settingsTable().size()));

    // Nothing on the page may be left without a row.
    static const QSet<QString> actions {"toolbarEditor", "playerStyleDuplicate", "playerStyleEdit", "playerStyleImport",
        "playerStyleExport", "playerStyleDelete", "clearRecent", "assoButton", "qt_spinbox_lineedit", "ScrollLeftButton"};
    for (auto *widget : page.scroller->widget()->findChildren<QWidget *>())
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
        check(!model.name(i).isEmpty(), id + " has a name");
        check(model.text(i).size() > 20 && model.text(i).endsWith('.'), id + " has a sentence");
        check(!model.appliesText(i).isEmpty(), id + " says when it applies");
        check(!model.control(i)->accessibleDescription().isEmpty(), id + " is described to screen readers");
        check(model.isDefault(i), id + " starts at its default");

        const auto drawn = [&] {
            const auto c = model.comparison(i);
            QImage before, after;
            if (SettingPictures::usesModel(info.picture))
            {
                SettingPictures::request(pictures, info.picture, c.before.picture, c.after.picture,
                                         page.pictureContext());
                wait(pictures);
                before = pictures.result().before;
                after = pictures.result().after;
            }
            else
            {
                before = SettingPictures::paint(info.picture, c.before.picture, page.pictureContext(), {320, 180});
                if (c.after.value.isValid())
                    after = SettingPictures::paint(info.picture, c.after.picture, page.pictureContext(), {320, 180});
            }
            check(!before.isNull() && !c.before.caption.isEmpty(), id + " has a picture");
            check(c.before.chosen || c.after.chosen, id + " marks the chosen side");
            if (info.picture == SettingPicture::NoEffect)
                return;
            check(!after.isNull() && !c.after.caption.isEmpty(), id + " has a second picture");
            check(before != after, id + ": the pictures differ");
        };
        drawn();

        // Change the setting to something else and go back.
        const auto c = model.comparison(i);
        QVariant other = c.before.value == model.defaultValue(i) ? c.after.value : c.before.value;
        if (info.picture == SettingPicture::NoEffect)
            other = !model.value(i).toBool();
        QSignalSpy changed(&model, &SettingsPageModel::valueChanged);
        if (info.picture == SettingPicture::Layout)
            page.ui.classicButton->click();
        else
            setControlValue(model.control(i), other);
        check(!model.isDefault(i), id + " can be changed");
        check(!changed.isEmpty(), id + " reports a change");
        drawn();
        model.reset(i);
        check(model.isDefault(i), id + " goes back to its default");
    }
    check(!page.ui.menuBarCheck->isChecked(), QStringLiteral("resetting the layout resets its options"));
}

void checkDrafts(Page &page)
{
    page.drafts.save();
    page.context.writes = 0;
    const auto turn = [&](const char *name, const QVariant &value) {
        setControlValue(page.model->control(page.row(name)), value);
    };
    turn("pointingCursor", false);
    turn("pipOnMinimizeVideo", false);
    turn("pipOnMinimizeMusic", false);
    turn("qt-window-transparency", 90);
    turn("qt-window-blur-type", 2);
    turn("qt-window-transparent-unfocused", true);
    check(page.context.writes == 0, QStringLiteral("nothing is written before Save"));
    turn("pipOnMinimizeMusic", true);
    page.drafts.save();
    check(page.context.writes == 5 && !page.context.hand && !page.context.video && page.context.music
          && qFuzzyCompare(page.context.side, .9) && page.context.kind == 2 && page.context.unfocused,
          QStringLiteral("Save writes what was changed, once"));
    page.drafts.save();
    check(page.context.writes == 5, QStringLiteral("a second Save writes nothing"));
    for (int i = 0; i < page.model->count(); ++i)
        page.model->reset(i);
}

void checkPanel(Page &page, terrikon::SettingsPreviewModel &pictures)
{
    page.resize(1100, 700);
    page.show();
    page.split->setPanel(new SettingsPreviewPanel(page.model, &pictures, [&page] { return page.pictureContext(); }));
    page.activateWindow();
    QApplication::processEvents();
    auto *panel = page.split->panel();
    check(page.split->placement() == SettingsSplit::Right, QStringLiteral("the panel is on the right"));

    const int seek = page.row("qt-edge-double-click-seek");
    page.model->control(seek)->setFocus();
    check(panel->current() == seek, QStringLiteral("the panel follows the keyboard"));
    const auto enter = [](QWidget *widget) {
        QEnterEvent event({1, 1}, {1, 1}, {1, 1});
        QApplication::sendEvent(widget, &event);
        QTest::qWait(200);
    };
    enter(page.ui.playPauseBox);
    check(panel->current() == seek, QStringLiteral("a resting pointer does not take the panel"));
    QCursor::setPos(QCursor::pos() + QPoint(7, 5));
    QTest::qWait(200); // for the events of the real pointer
    enter(page.ui.accentColorLabel);
    check(panel->current() == page.row("accentColorMode"),
          QStringLiteral("the panel follows the pointer, not %1").arg(page.model->name(panel->current())));
    wait(pictures);
    check(!panel->picture(false).isNull() && panel->picture(false) != panel->picture(true),
          QStringLiteral("the panel shows the pictures of the accent"));

    // The button resets this setting only.
    auto *reset = panel->findChild<QPushButton *>();
    page.ui.treePlaylist->setChecked(true);
    check(!reset->isEnabled(), QStringLiteral("nothing to reset"));
    page.ui.accentColorMode->setCurrentIndex(1);
    check(reset->isEnabled(), QStringLiteral("a change can be reset"));
    reset->click();
    check(page.ui.accentColorMode->currentIndex() == 0 && !reset->isEnabled() && page.ui.treePlaylist->isChecked(),
          QStringLiteral("the button resets one setting"));
    page.ui.treePlaylist->setChecked(false);

    // Other sizes, and no panel at all.
    page.resize(560, 700);
    QApplication::processEvents();
    check(page.split->placement() == SettingsSplit::Below, QStringLiteral("a narrow page has it below"));
    page.resize(560, 280);
    QApplication::processEvents();
    check(page.split->placement() == SettingsSplit::Folded, QStringLiteral("a small page folds it"));
    page.split->setPanel(nullptr);
    check(page.scroller->size() == page.split->size(), QStringLiteral("without a panel the settings get the room"));
    enter(page.ui.playPauseBox); // the filters are gone with the panel
    page.hide();
}

// For looking at the page: the dialog around it is a stand-in made of the
// same layouts, the page and the panel are the real ones.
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

void shots(const QString &repo, const QHash<QString, QVariant> &defaults, terrikon::SettingsPreviewModel &pictures,
           const QString &output, const QString &prefix)
{
    QDir().mkpath(output);
    const auto shot = [&](const QString &name, const QString &colors, QSize size, const char *control) {
        setColors(colors);
        QDialog dialog;
        auto *layout = new QVBoxLayout(&dialog);
        layout->setContentsMargins(9, 9, 9, 9);
        auto *categories = new QWidget;
        auto *flow = new FlowLayout(categories);
        for (const char *title : {"Interface", "Audio", "Video", "Subtitles / OSD", "Input / Codecs", "Hotkeys"})
        {
            auto *button = new QToolButton;
            button->setText(qtr(title));
            QPixmap icon(repo + "/modules/gui/qt/pixmaps/prefs/spref_"
                         + QString(title).section(' ', 0, 0).toLower() + ".svg");
            button->setIcon(icon);
            button->setIconSize({48, 48});
            button->setMinimumWidth(88);
            button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            button->setAutoRaise(true);
            flow->addWidget(button);
        }
        auto *body = new QWidget;
        auto *bodyLayout = new QVBoxLayout(body);
        bodyLayout->setContentsMargins(6, 0, 0, 3);
        auto *title = new QLabel(qtr("Interface Settings"));
        QFont font = title->font();
        font.setPointSize(font.pointSize() + 6);
        title->setFont(font);
        bodyLayout->addWidget(title);
        auto *page = new Page(repo, defaults);
        page->split->setPanel(new SettingsPreviewPanel(page->model, &pictures,
                                                       [page] { return page->pictureContext(); }));
        bodyLayout->addWidget(page, 1);
        layoutSimplePanels(*layout, *categories, *body);
        auto *types = new QGroupBox(qtr("Show settings"));
        auto *typesLayout = new FlowLayout(types);
        for (const char *view : {"Main", "All, by module", "All, as a list"})
            typesLayout->addWidget(new QRadioButton(qtr(view)));
        auto *buttons = new QDialogButtonBox;
        buttons->addButton(qtr("&Save"), QDialogButtonBox::AcceptRole);
        buttons->addButton(qtr("&Cancel"), QDialogButtonBox::RejectRole);
        buttons->addButton(qtr("&Reset Preferences"), QDialogButtonBox::ResetRole);
        auto *footer = new QWidget;
        layoutFooter(*footer, *types, *buttons);
        layout->addWidget(footer);

        dialog.resize(size);
        dialog.show();
        const int row = page->row(control);
        page->model->control(row)->setFocus();
        page->split->panel()->setCurrent(row);
        QTest::qWait(50);
        page->scroller->ensureWidgetVisible(page->model->control(row), 0, 120);
        wait(pictures);
        QTest::qWait(50);
        check(dialog.grab().save(output + '/' + prefix + name + ".png"), name);
        std::printf("%s%s: placement %d, dialog %dx%d\n", qPrintable(prefix), qPrintable(name),
                    int(page->split->placement()), dialog.width(), dialog.height());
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

    // All pictures on one sheet.
    for (const QString &colors : {QStringLiteral("light"), QStringLiteral("dark")})
    {
        setColors(colors);
        Page page(repo, defaults);
        constexpr int w = 256, h = 144, columns = 6;
        const int rows = (page.model->count() + columns / 2 - 1) / (columns / 2);
        QImage sheet(columns * (w + 8), rows * (h + 26), QImage::Format_RGB32);
        sheet.fill(page.palette().color(QPalette::Window));
        QPainter painter(&sheet);
        painter.setPen(page.palette().color(QPalette::WindowText));
        for (int i = 0; i < page.model->count(); ++i)
        {
            const auto c = page.model->comparison(i);
            const auto picture = page.model->info(i).picture;
            const QPoint at((i % (columns / 2)) * 2 * (w + 8), i / (columns / 2) * (h + 26));
            QImage before, after;
            if (SettingPictures::usesModel(picture))
            {
                SettingPictures::request(pictures, picture, c.before.picture, c.after.picture, page.pictureContext());
                wait(pictures);
                before = pictures.result().before;
                after = pictures.result().after;
            }
            else
            {
                before = SettingPictures::paint(picture, c.before.picture, page.pictureContext(), {w, h});
                if (c.after.value.isValid())
                    after = SettingPictures::paint(picture, c.after.picture, page.pictureContext(), {w, h});
            }
            painter.drawImage(QRect(at, QSize(w, h)), before);
            if (!after.isNull())
                painter.drawImage(QRect(at + QPoint(w + 4, 0), QSize(w, h)), after);
            painter.drawText(QRect(at + QPoint(0, h), QSize(2 * w, 22)), Qt::AlignLeft | Qt::AlignVCenter,
                             page.model->name(i) + " [" + c.before.caption + " | " + c.after.caption + ']');
        }
        painter.end();
        sheet.save(output + '/' + prefix + "sheet-" + colors + ".png");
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
                          {"scale", "of the screen", "factor"}});
    arguments.addPositionalArgument("repo", "source tree");
    arguments.process(app);
    check(arguments.positionalArguments().size() == 1, QStringLiteral("the source tree is given"));
    const QString repo = arguments.positionalArguments().first();
    if (arguments.isSet("font"))
    {
        const int id = QFontDatabase::addApplicationFont(arguments.value("font"));
        QFont font(QFontDatabase::applicationFontFamilies(id).value(0), 9);
        QApplication::setFont(font);
    }
    PoTranslator translator(arguments.values("po"));
    if (arguments.isSet("po"))
        QCoreApplication::installTranslator(&translator);

    const auto defaults = declaredDefaults(repo);
    for (const auto &info : settingsTable())
        check(!info.option || defaults.contains(QLatin1String(info.option)),
              QStringLiteral("the option %1 exists").arg(info.option));

    // No VLC object: pictures of filters are the only ones that need it.
    terrikon::SettingsPreviewModel pictures(nullptr, true);
    if (arguments.isSet("shots"))
    {
        shots(repo, defaults, pictures, arguments.value("shots"), arguments.value("prefix"));
        return 0;
    }
    {
        Page page(repo, defaults);
        checkRows(page, pictures);
        checkDrafts(page);
        checkPanel(page, pictures);
        std::printf("%d settings: pictures, texts, resets, drafts and the panel passed\n", page.model->count());
    }
}
