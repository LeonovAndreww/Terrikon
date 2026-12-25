// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "settings_page_model.hpp"

#include "draft_settings.hpp"
#include "qt.hpp"

#include <QEvent>
#include <QGuiApplication>
#include <QLabel>
#include <QStyleHints>
#include <QTreeWidget>

#include <algorithm>

namespace prefs
{

namespace
{
QString plainText(QString text)
{
    text.remove(QLatin1Char('&'));
    text = text.section(QLatin1Char('\n'), 0, 0).trimmed();
    while (text.endsWith(QLatin1Char(':')) || text.endsWith(QChar(0xff1a)))
        text.chop(1);
    return text;
}
}

SettingsPageModel::SettingsPageModel(SettingsPage kind, QWidget *page, const Defaults &defaults, QObject *parent)
    : QObject(parent)
{
    const auto widgets = page->findChildren<QWidget *>();
    const auto find = [&widgets](const char *name) -> QWidget * {
        for (auto *widget : widgets)
            if (widget->objectName() == QLatin1String(name))
                return widget;
        return nullptr;
    };
    for (const char *name : {"modernButton", "classicButton", "skins"})
        if (auto *button = find(name))
            m_layouts << button;

    for (const auto &info : settingsTable(kind))
    {
        auto *control = find(info.control);
        if (!control)
            continue;
        const QVariant stored = info.option ? defaults(info.option) : QVariant();
        if (info.option && !stored.isValid())
            continue;
        Row row {&info, control, {control}, {}};
        for (auto *widget : widgets)
            if (widget->property("settingControl").toString() == control->objectName())
                row.widgets << widget;
        for (auto *widget : widgets)
            if (auto *label = qobject_cast<QLabel *>(widget); label && row.widgets.contains(label->buddy()))
                row.widgets << label;
        row.defaultValue = info.option ? fromStored(row, stored)
                         : qobject_cast<QTreeWidget *>(control) ? QVariant()
                         : qobject_cast<QAbstractButton *>(control) && info.picture != SettingPicture::Layout
                         ? QVariant(info.fallback != 0) : QVariant(info.fallback);
        m_rows << row;
        watch(m_rows.size() - 1);
        // The first stop of the keyboard can be a slider or a browse button.
        for (auto *widget : std::as_const(row.widgets))
            if (widget->focusPolicy() != Qt::NoFocus && widget->accessibleDescription().isEmpty())
                widget->setAccessibleDescription(text(m_rows.size() - 1) + QLatin1Char(' ')
                                                 + appliesText(m_rows.size() - 1));
    }

    // A layout is a set of values of these options, and their defaults are
    // not always one of the two that have a button.
    for (int i = 0; i < m_rows.size(); ++i)
        for (const char *name : {"menuBarCheck", "titleBarCheckBox", "pinVideoControlsCheckbox"})
            if (m_rows.at(i).control->objectName() == QLatin1String(name))
                m_layoutOptions << i;
    for (auto &row : m_rows)
        if (row.info->picture == SettingPicture::Layout)
        {
            const auto on = [this](int i) { return defaultValue(i).toBool(); };
            const int count = std::count_if(m_layoutOptions.cbegin(), m_layoutOptions.cend(), on);
            row.defaultValue = !count ? 0 : count == m_layoutOptions.size() ? 1 : -1;
            m_skinsAtOpen = value(&row - m_rows.data()) == SkinsLayout;
        }
}

void SettingsPageModel::watch(int row)
{
    const auto notify = [this, row] { emit valueChanged(row); };
    auto *control = m_rows.at(row).control;
    if (m_rows.at(row).info->picture == SettingPicture::Layout)
    {
        for (auto *button : m_layouts)
            connect(qobject_cast<QAbstractButton *>(button), &QAbstractButton::toggled, this, notify);
    }
    else if (control->property(colorProperty).isValid())
        control->installEventFilter(this);
    else if (auto *font = qobject_cast<QFontComboBox *>(control))
        connect(font, &QFontComboBox::currentFontChanged, this, notify);
    else if (auto *button = qobject_cast<QAbstractButton *>(control))
        connect(button, &QAbstractButton::toggled, this, notify);
    else if (auto *combo = qobject_cast<QComboBox *>(control))
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, notify);
    else if (auto *spin = qobject_cast<QSpinBox *>(control))
        connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, notify);
    else if (auto *spin = qobject_cast<QDoubleSpinBox *>(control))
        connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, notify);
    else if (auto *edit = qobject_cast<QLineEdit *>(control))
        connect(edit, &QLineEdit::textChanged, this, notify);
    else if (auto *list = qobject_cast<QListWidget *>(control))
        connect(list, &QListWidget::currentItemChanged, this, notify);
}

bool SettingsPageModel::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::DynamicPropertyChange
        && static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName() == colorProperty)
        notifyChanged(watched);
    return QObject::eventFilter(watched, event);
}

int SettingsPageModel::indexOf(const QObject *widget) const
{
    for (int i = 0; i < m_rows.size(); ++i)
        for (const auto *own : m_rows.at(i).widgets)
            if (own == widget)
                return i;
    return -1;
}

QString SettingsPageModel::name(int index) const
{
    const Row &row = m_rows.at(index);
    if (row.info->name)
        return qtr(row.info->name);
    if (auto *button = qobject_cast<QAbstractButton *>(row.control))
        return plainText(button->text());
    if (!row.control->accessibleName().isEmpty())
        return plainText(row.control->accessibleName());
    for (auto *widget : row.widgets)
        if (auto *label = qobject_cast<QLabel *>(widget))
            return plainText(label->text());
    return {};
}

QString SettingsPageModel::text(int row) const
{
    return qtr(info(row).text);
}

bool SettingsPageModel::isDefault(int row) const
{
    if (info(row).picture != SettingPicture::Layout)
        return value(row) == defaultValue(row);
    return value(row) != SkinsLayout
        && std::all_of(m_layoutOptions.cbegin(), m_layoutOptions.cend(), [this](int i) { return isDefault(i); });
}

SettingApplies SettingsPageModel::applies(int row) const
{
    // Skins are another interface, chosen when the player starts.
    if (info(row).picture == SettingPicture::Layout && (value(row) == SkinsLayout) != m_skinsAtOpen)
        return SettingApplies::Restart;
    return info(row).applies;
}

QString SettingsPageModel::appliesText(int row) const
{
    switch (applies(row))
    {
    case SettingApplies::Restart:   return qtr("Needs a restart of the player.");
    case SettingApplies::NextMedia: return qtr("No restart needed. Works from the next file you open.");
    default:                        return qtr("No restart needed. Works after you save.");
    }
}

QVariant SettingsPageModel::fromStored(const Row &row, const QVariant &stored) const
{
    if (row.control->property(colorProperty).isValid())
        return stored.toInt();
    if (qobject_cast<QFontComboBox *>(row.control))
        return stored.toString();
    if (auto *combo = qobject_cast<QComboBox *>(row.control))
    {
        for (int i = 0; i < combo->count(); ++i)
            if (combo->itemData(i).isValid() && combo->itemData(i).toString() == stored.toString())
                return i;
        return combo->itemData(0).isValid() ? 0 : stored.toInt();
    }
    if (qobject_cast<QAbstractButton *>(row.control))
        return stored.toBool();
    if (auto *spin = qobject_cast<QSpinBox *>(row.control))
        // Shares of 1 are shown in percent.
        return stored.typeId() == QMetaType::Double && spin->suffix() == QLatin1String("%")
            ? qRound(stored.toDouble() * 100) : stored.toInt();
    if (qobject_cast<QDoubleSpinBox *>(row.control))
        return stored.toDouble();
    return stored.toString();
}

QVariant SettingsPageModel::value(int index) const
{
    const Row &row = m_rows.at(index);
    if (row.info->picture != SettingPicture::Layout)
        return controlValue(row.control);
    for (int i = 0; i < m_layouts.size(); ++i)
        if (controlValue(m_layouts.at(i)).toBool())
            return i;
    return -1; // a mixture of the two
}

void SettingsPageModel::reset(int index)
{
    const Row &row = m_rows.at(index);
    if (row.info->picture == SettingPicture::Layout)
    {
        // The click also leaves the skins.
        qobject_cast<QAbstractButton *>(m_layouts.first())->click();
        for (int i : m_layoutOptions)
            reset(i);
    }
    else
        setControlValue(row.control, row.defaultValue);
}

QString SettingsPageModel::valueText(int index, const QVariant &value) const
{
    const Row &row = m_rows.at(index);
    if (row.info->picture == SettingPicture::Layout)
    {
        auto *button = qobject_cast<QAbstractButton *>(m_layouts.value(value.toInt()));
        return button ? plainText(button->text()) : qtr("Custom");
    }
    if (row.control->property(colorProperty).isValid())
        return QColor(QRgb(value.toInt())).name().toUpper();
    if (qobject_cast<QFontComboBox *>(row.control))
        return value.toString();
    if (auto *radio = qobject_cast<QRadioButton *>(row.control))
    {
        // The name of the button that is on.
        for (auto *part : row.widgets)
            if (auto *other = qobject_cast<QRadioButton *>(part); other && (other == radio) == value.toBool())
                return plainText(other->text());
    }
    if (qobject_cast<QAbstractButton *>(row.control))
        return value.toBool() ? qtr("On") : qtr("Off");
    if (auto *combo = qobject_cast<QComboBox *>(row.control))
        return combo->itemText(value.toInt());
    if (auto *spin = qobject_cast<QSpinBox *>(row.control))
        return spin->prefix() + spin->locale().toString(value.toInt()) + spin->suffix();
    if (auto *spin = qobject_cast<QDoubleSpinBox *>(row.control))
        return spin->textFromValue(value.toDouble());
    if (auto *list = qobject_cast<QListWidget *>(row.control))
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->data(Qt::UserRole) == value)
                return list->item(i)->text();
    return value.toString().isEmpty() ? qtr("None") : value.toString();
}

QVariant SettingsPageModel::pictureValue(const Row &row, const QVariant &value) const
{
    if (qobject_cast<QFontComboBox *>(row.control))
        return value;
    if (auto *combo = qobject_cast<QComboBox *>(row.control))
        if (combo->itemData(value.toInt()).isValid())
            return combo->itemData(value.toInt());
    return value;
}

SettingsPageModel::Comparison SettingsPageModel::comparison(int index) const
{
    const Row &row = m_rows.at(index);
    const SettingInfo &info = *row.info;
    const QVariant current = value(index);
    const auto side = [&](const QVariant &value) {
        return Side {value, pictureValue(row, value), valueText(index, value), value == current};
    };

    if (info.picture == SettingPicture::Layout)
        return {side(0), side(1)};
    if (qobject_cast<QAbstractButton *>(row.control) && !row.control->property(colorProperty).isValid())
        return {side(false), side(true)};
    if (info.picture == SettingPicture::ColorScheme)
    {
        // Light against dark. System is whichever of them it means now.
        Comparison result {side(1), side(2)};
        if (current == 0)
        {
            const bool dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
            Side &now = dark ? result.after : result.before;
            now.chosen = true;
            now.caption = QStringLiteral("%1 (%2)").arg(valueText(index, 0), now.caption);
        }
        return result;
    }

    const QVariant plain = info.plain ? fromStored(row, QString::fromLatin1(info.plain)) : row.defaultValue;
    QVariant other = current;
    if (other == plain)
        other = info.example ? fromStored(row, QString::fromLatin1(info.example)) : row.defaultValue;
    if (other == plain)
    {
        // Any other value of the control.
        if (auto *combo = qobject_cast<QComboBox *>(row.control))
        {
            for (int i = 0; i < combo->count() && other == plain; ++i)
                if (combo->itemData(i, Qt::AccessibleDescriptionRole) != QLatin1String("separator")
                    && combo->itemData(i) != combo->itemData(plain.toInt()))
                    other = i;
        }
        else if (auto *list = qobject_cast<QListWidget *>(row.control))
        {
            for (int i = 0; i < list->count() && other == plain; ++i)
                other = list->item(i)->data(Qt::UserRole);
        }
        else if (auto *spin = qobject_cast<QSpinBox *>(row.control))
            other = plain.toInt() < spin->maximum() ? spin->maximum() : spin->minimum();
        else
            other = QStringLiteral("…");
    }
    Comparison result {side(plain), side(other)};
    if (!result.after.chosen)
        result.after.caption = qtr("Example: %1").arg(result.after.caption);
    return result;
}

}
