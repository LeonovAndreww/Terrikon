// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef VLC_QT_DRAFT_SETTINGS_HPP
#define VLC_QT_DRAFT_SETTINGS_HPP

#include <QAbstractButton>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QRadioButton>
#include <QSlider>
#include <QSpinBox>
#include <QVariant>

#include <functional>
#include <utility>
#include <vector>

namespace prefs
{

// A colour button keeps its colour here, as 0xRRGGBB.
inline constexpr char colorProperty[] = "settingColor";

// What a control holds, whatever its kind: checked, index, number, text,
// colour or, for a list, the id stored in the selected item.
inline QVariant controlValue(const QWidget *control)
{
    if (const QVariant color = control->property(colorProperty); color.isValid())
        return color;
    if (auto *font = qobject_cast<const QFontComboBox *>(control))
        return font->currentFont().family();
    if (auto *button = qobject_cast<const QAbstractButton *>(control))
        return button->isChecked();
    if (auto *combo = qobject_cast<const QComboBox *>(control))
        return combo->currentIndex();
    if (auto *spin = qobject_cast<const QSpinBox *>(control))
        return spin->value();
    if (auto *spin = qobject_cast<const QDoubleSpinBox *>(control))
        return spin->value();
    if (auto *slider = qobject_cast<const QAbstractSlider *>(control))
        return slider->value();
    if (auto *edit = qobject_cast<const QLineEdit *>(control))
        return edit->text();
    if (auto *list = qobject_cast<const QListWidget *>(control))
        return list->currentItem() ? list->currentItem()->data(Qt::UserRole) : QVariant();
    return {};
}

inline void setControlValue(QWidget *control, const QVariant &value)
{
    if (control->property(colorProperty).isValid())
        control->setProperty(colorProperty, value.toInt());
    else if (auto *font = qobject_cast<QFontComboBox *>(control))
        font->setCurrentFont(QFont(value.toString()));
    else if (qobject_cast<QRadioButton *>(control) && !value.toBool())
    {
        // Only another button of the group switches a radio button off.
        for (auto *other : control->parentWidget()->findChildren<QRadioButton *>(Qt::FindDirectChildrenOnly))
            if (other != control)
                other->setChecked(true);
    }
    else if (auto *button = qobject_cast<QAbstractButton *>(control))
        button->setChecked(value.toBool());
    else if (auto *combo = qobject_cast<QComboBox *>(control))
        combo->setCurrentIndex(value.toInt());
    else if (auto *spin = qobject_cast<QSpinBox *>(control))
        spin->setValue(value.toInt());
    else if (auto *spin = qobject_cast<QDoubleSpinBox *>(control))
        spin->setValue(value.toDouble());
    else if (auto *slider = qobject_cast<QAbstractSlider *>(control))
        slider->setValue(value.toInt());
    else if (auto *edit = qobject_cast<QLineEdit *>(control))
        edit->setText(value.toString());
    else if (auto *list = qobject_cast<QListWidget *>(control))
    {
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->data(Qt::UserRole) == value)
                list->setCurrentRow(i);
    }
}

// Controls whose values live outside the generic VLC option controls. Nothing
// is written before save(), so closing the dialog has nothing to undo.
class DraftSettings
{
public:
    void add(QWidget *control, std::function<void(const QVariant &)> write)
    {
        m_rows.push_back({control, controlValue(control), std::move(write)});
    }

    void save()
    {
        for (auto &row : m_rows)
        {
            const QVariant value = controlValue(row.control);
            if (value == row.saved)
                continue;
            row.write(value);
            row.saved = value;
        }
    }

private:
    struct Row
    {
        QWidget *control;
        QVariant saved;
        std::function<void(const QVariant &)> write;
    };
    std::vector<Row> m_rows;
};

}

#endif
