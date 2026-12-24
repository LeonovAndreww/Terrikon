// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef VLC_QT_INTERFACE_ADDITIONS_HPP
#define VLC_QT_INTERFACE_ADDITIONS_HPP

// Rows added in code to the generated Interface page. They are templates on
// the context (MainCtx) and on the option binding, so that a test can build
// the same page without a running player.

#include "qt.hpp"
#include "draft_settings.hpp"
#include "preferences_layout.hpp"
#include "terrikon/player_aids.hpp"

#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>

#include <algorithm>
#include <initializer_list>

namespace prefs
{

// Marks a widget as a part of the setting whose main control has this name.
inline void partOf(QWidget *part, const QWidget *control)
{
    part->setProperty("settingControl", control->objectName());
}

template <typename Ui>
void markParts(Ui &ui)
{
    for (QWidget *part : std::initializer_list<QWidget *>{ui.modernImage, ui.classicButton, ui.classicImage,
                                                          ui.skins, ui.skinImage})
        partOf(part, ui.modernButton);
    partOf(ui.intfScaleFactorSlider, ui.intfScaleFactorSpinBox);
    partOf(ui.accentColorButton, ui.accentColorMode);
    partOf(ui.skinBrowse, ui.fileSkin);
}

// The last item of the generated page is a spacer.
inline void addToPage(QWidget &page, QWidget *widget)
{
    if (auto *layout = qobject_cast<QBoxLayout *>(page.layout()))
        layout->insertWidget(layout->count() - 1, widget);
    else if (page.layout())
        page.layout()->addWidget(widget);
}

// `bind(option, checkbox)` attaches a VLC option.
template <typename Bind>
void addAids(QWidget &page, const QString &title, bool library, Bind bind)
{
    auto *group = new QGroupBox(title, &page);
    auto *layout = new QVBoxLayout(group);
    const auto add = [&](const char *option, const char *name, const char *description) {
        auto *box = new PrefsWrapCheckBox(qtr(name), group);
        box->setObjectName(QLatin1String(option));
        if (description)
            box->setToolTip(qtr(description));
        layout->addWidget(box);
        bind(option, box);
    };
    for (const auto &aid : terrikon::playerAids)
        if (aid.library == library)
            add(aid.option, aid.name, aid.description);
    if (!library)
        add(terrikon::volumeStepCap, N_("Stop volume steps at 100%"), nullptr);
    addToPage(page, group);
}

// Settings of the player that its own menus offer too, so that they do not
// disappear together with a button removed from the control bar.
// `bindList(option, label, combo)` attaches a VLC option with named values.
template <typename Context, typename Bind, typename BindList>
void addPlayerLook(QWidget &page, Context *ctx, DraftSettings &drafts, Bind bind, BindList bindList)
{
    auto *group = new QGroupBox(qtr("Player"), &page);
    auto *grid = new QGridLayout(group);
    grid->setColumnStretch(0, 1);
    const auto addRow = [&](const char *name, const QString &text, QWidget *control) {
        auto *label = new QLabel(text, group);
        label->setWordWrap(true);
        label->setBuddy(control);
        control->setObjectName(QLatin1String(name));
        const int row = grid->rowCount();
        grid->addWidget(label, row, 0);
        grid->addWidget(control, row, 1);
        return label;
    };
    auto *waves = new QComboBox(group);
    auto *wavesLabel = addRow("qt-waveform-style", qtr("Sound waves along the seek bar"), waves);
    bindList("qt-waveform-style", wavesLabel, waves);

    const auto addOpacity = [&](const char *name, const QString &text, double value, auto write) {
        auto *spin = new QSpinBox(group);
        spin->setRange(20, 100);
        spin->setSuffix(QStringLiteral("%"));
        spin->setValue(qRound(value * 100));
        addRow(name, text, spin);
        drafts.add(spin, [write](const QVariant &v) { write(v.toInt() / 100.); });
    };
    addOpacity("qt-overlay-opacity", qtr("Opacity of the see-through parts of the player"),
               ctx->overlayOpacity(), [ctx](double v) { ctx->setOverlayOpacity(v); });
    addOpacity("qt-panel-opacity", qtr("Opacity of the solid parts of the player"),
               ctx->panelOpacity(), [ctx](double v) { ctx->setPanelOpacity(v); });

    const auto addBox = [&](const char *option, const QString &text) {
        auto *box = new PrefsWrapCheckBox(text, group);
        box->setObjectName(QLatin1String(option));
        grid->addWidget(box, grid->rowCount(), 0, 1, 2);
        bind(option, box);
    };
    addBox("qt-seek-thumbnails", qtr("Thumbnails while seeking"));
    addBox("qt-back-to-pip", qtr("Keep playing in a small view when leaving the player"));
    addBox("qt-pip-rounded", qtr("Rounded corners for picture in picture"));
    addToPage(page, group);
}

// The transparency of the window, below the scale and in the same columns.
// The window shows it while it is edited, but nothing is stored.
template <typename Context>
void addWindowLook(QGridLayout &grid, int column, int spinColumn, Context *ctx, DraftSettings &drafts)
{
    int row = grid.rowCount();
    const auto addSlider = [&](const char *name, const QString &text, const QString &tip, int max,
                               const QString &suffix, int value, auto write) {
        auto *label = new QLabel(text);
        label->setWordWrap(true);
        auto *slider = new QSlider(Qt::Horizontal);
        auto *spin = new QSpinBox;
        spin->setObjectName(QLatin1String(name));
        partOf(slider, spin);
        slider->setRange(0, max);
        spin->setRange(0, max);
        spin->setSuffix(suffix);
        label->setBuddy(slider);
        label->setToolTip(tip);
        slider->setToolTip(tip);
        slider->setValue(value);
        spin->setValue(value);
        spin->setAccessibleName(text);
        grid.addWidget(label, row, 0, 1, column);
        grid.addWidget(slider, row, column);
        grid.addWidget(spin, row, spinColumn);
        ++row;
        QObject::connect(slider, &QSlider::valueChanged, spin, &QSpinBox::setValue);
        QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), slider, &QSlider::setValue);
        drafts.add(spin, write);
        return std::make_pair(slider, spin);
    };
    const QString percent = QStringLiteral("%");
    const auto side = addSlider("qt-window-transparency", qtr("Window transparency:"),
                                qtr("How much of the desktop shows through the side bar"),
                                100, percent, qRound(ctx->windowTransparency() * 100),
                                [ctx](const QVariant &v) { ctx->setWindowTransparency(v.toInt() / 100.); });
    const auto area = addSlider("qt-window-content-transparency", qtr("Main area transparency:"),
                                qtr("How much of the desktop shows through the main area, behind the tiles and the lists"),
                                100, percent, qRound(ctx->windowContentTransparency() * 100),
                                [ctx](const QVariant &v) { ctx->setWindowContentTransparency(v.toInt() / 100.); });

    auto *typeLabel = new QLabel(qtr("Kind of the transparency:"));
    typeLabel->setWordWrap(true);
    auto *type = new QComboBox;
    type->setObjectName(QStringLiteral("qt-window-blur-type"));
    type->addItem(qtr("Acrylic: blurred, richer colors"));
    type->addItem(qtr("Frosted glass: blurred"));
    type->addItem(qtr("Clear glass: not blurred"));
    type->setCurrentIndex(std::clamp(ctx->windowBlurType(), 0, 2));
    typeLabel->setBuddy(type);
    grid.addWidget(typeLabel, row, 0, 1, column);
    grid.addWidget(type, row, column, 1, -1);
    ++row;
    drafts.add(type, [ctx](const QVariant &v) { ctx->setWindowBlurType(v.toInt()); });

    const auto blur = addSlider("qt-window-blur", qtr("Blur:"),
                                qtr("How much the desktop behind the window is blurred"),
                                60, QString(), ctx->windowBlur(),
                                [ctx](const QVariant &v) { ctx->setWindowBlur(v.toInt()); });
    const auto blurShown = [blur, type] {
        blur.first->setEnabled(type->currentIndex() != 2);
        blur.second->setEnabled(type->currentIndex() != 2);
    };
    blurShown();
    QObject::connect(type, QOverload<int>::of(&QComboBox::currentIndexChanged), blur.first, blurShown);

    auto *unfocused = new PrefsWrapCheckBox(qtr("Keep it when the window is not focused"));
    unfocused->setObjectName(QStringLiteral("qt-window-transparent-unfocused"));
    unfocused->setChecked(ctx->windowTransparentUnfocused());
    grid.addWidget(unfocused, row, column, 1, -1);
    drafts.add(unfocused, [ctx](const QVariant &v) { ctx->setWindowTransparentUnfocused(v.toBool()); });

    const auto preview = [ctx, side = side.second, area = area.second, type, blur = blur.second, unfocused] {
        ctx->setWindowLookPreview(typename Context::WindowLook {side->value() / 100., area->value() / 100.,
            type->currentIndex(), blur->value(), unfocused->isChecked()});
    };
    for (auto *spin : {side.second, area.second, blur.second})
        QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), spin, preview);
    QObject::connect(type, QOverload<int>::of(&QComboBox::currentIndexChanged), type, preview);
    QObject::connect(unfocused, &QAbstractButton::toggled, unfocused, preview);
}

// What minimizing does while playing, and the cursor.
template <typename Context>
void addWindowBehavior(QWidget &page, Context *ctx, DraftSettings &drafts)
{
    const auto add = [&](const char *name, const QString &text, bool on, auto write) {
        auto *box = new PrefsWrapCheckBox(text, &page);
        box->setObjectName(QLatin1String(name));
        box->setChecked(on);
        addToPage(page, box);
        drafts.add(box, [write](const QVariant &v) { write(v.toBool()); });
    };
    add("pipOnMinimizeVideo", qtr("Minimizing during a video goes to picture in picture"),
        ctx->pipOnMinimizeVideo(), [ctx](bool on) { ctx->setPipOnMinimizeVideo(on); });
    add("pipOnMinimizeMusic", qtr("Minimizing during music shows the mini window"),
        ctx->pipOnMinimizeMusic(), [ctx](bool on) { ctx->setPipOnMinimizeMusic(on); });
    add("pointingCursor", qtr("Change the cursor over interactive elements"),
        ctx->isPointingCursor(), [ctx](bool on) { ctx->setPointingCursor(on); });
}

}

#endif
