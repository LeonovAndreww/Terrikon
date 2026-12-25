// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef VLC_QT_SETTINGS_PAGE_MODEL_HPP
#define VLC_QT_SETTINGS_PAGE_MODEL_HPP

#include "settings_table.hpp"

#include <QList>
#include <QObject>
#include <QVariant>

#include <functional>

class QWidget;

namespace prefs
{

// The settings of a page, found by the object names in settingsTable(). It
// reads and changes only the controls: what they hold is a draft until the
// page is saved, and this includes a reset to the default.
class SettingsPageModel : public QObject
{
    Q_OBJECT
public:
    // The default of a VLC option, or an invalid value when there is no such
    // option in this build. Its row is then left out.
    using Defaults = std::function<QVariant(const char *option)>;

    // One picture of a comparison. `value` is what the control would hold.
    struct Side
    {
        QVariant value;
        QVariant picture;
        QString caption;
        bool chosen = false;
    };
    struct Comparison
    {
        Side before, after;
    };

    SettingsPageModel(SettingsPage kind, QWidget *page, const Defaults &defaults, QObject *parent = nullptr);

    int count() const { return m_rows.size(); }
    const SettingInfo &info(int row) const { return *m_rows.at(row).info; }
    QWidget *control(int row) const { return m_rows.at(row).control; }
    // The control with its label and its other parts.
    const QList<QWidget *> &widgets(int row) const { return m_rows.at(row).widgets; }
    int indexOf(const QObject *widget) const;

    QString name(int row) const;
    QString text(int row) const;
    SettingApplies applies(int row) const;
    QString appliesText(int row) const;
    QString valueText(int row, const QVariant &value) const;

    QVariant value(int row) const;
    // Invalid for a table: each of its lines has a default.
    QVariant defaultValue(int row) const { return m_rows.at(row).defaultValue; }
    bool isDefault(int row) const;
    void reset(int row);

    Comparison comparison(int row) const;

    // For a change that the signals of the control do not tell.
    void notifyChanged(const QObject *control) { if (const int row = indexOf(control); row >= 0) emit valueChanged(row); }

    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void valueChanged(int row);

private:
    struct Row
    {
        const SettingInfo *info;
        QWidget *control;
        QList<QWidget *> widgets;
        QVariant defaultValue;
    };
    QVariant fromStored(const Row &row, const QVariant &stored) const;
    QVariant pictureValue(const Row &row, const QVariant &value) const;
    void watch(int row);

    QList<Row> m_rows;
    enum { SkinsLayout = 2 }; // its place in m_layouts
    QList<QWidget *> m_layouts; // the radio buttons of the window layouts
    QList<int> m_layoutOptions; // the rows that a layout changes
    bool m_skinsAtOpen = false;
};

}

#endif
