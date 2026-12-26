// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef VLC_QT_SETTINGS_PREVIEW_PANEL_HPP
#define VLC_QT_SETTINGS_PREVIEW_PANEL_HPP

#include "settings_pictures.hpp"

#include <QPoint>
#include <QTimer>
#include <QWidget>

#include <functional>

class QBoxLayout;
class QLabel;
class QPushButton;
class QScrollArea;
namespace terrikon { class SettingsPreviewModel; }

namespace prefs
{
class ComparisonView;
class SettingsPageModel;

// Explains the setting under the pointer or the keyboard focus: a picture
// without and with it, its name, a sentence, and a way back to its default.
// Pictures are still, so there is nothing to stop for reduced motion.
class SettingsPreviewPanel : public QWidget
{
    Q_OBJECT
public:
    SettingsPreviewPanel(SettingsPageModel *model, terrikon::SettingsPreviewModel *pictures,
                         std::function<PictureContext()> context, QWidget *parent = nullptr);

    int current() const { return m_current; }
    void setCurrent(int row);
    // Pictures above the text, or beside it in a low panel.
    void setBeside(bool beside);
    // The pictures now shown, for tests.
    QImage picture(bool after) const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void refresh();
    void takeModelPictures();

    SettingsPageModel *const m_model;
    terrikon::SettingsPreviewModel *const m_pictures;
    const std::function<PictureContext()> m_context;
    // The pages share one model. Answers to other requests are not ours.
    quint64 m_request = 0;
    bool m_waiting = false; // for the pictures of the current setting
    int m_current = -1;
    int m_pointed = -1;
    QPoint m_pointerAtFocus;
    QTimer m_pointerRest;
    QBoxLayout *m_layout;
    ComparisonView *m_view;
    QLabel *m_name, *m_text, *m_applies, *m_default;
    QPushButton *m_reset;
};

// The settings with the panel on the right, below them in a narrow window,
// or folded behind a button in a very small one.
class SettingsSplit : public QWidget
{
    Q_OBJECT
public:
    enum Placement { NoPanel, Right, Below, Folded };

    explicit SettingsSplit(QScrollArea *settings, QWidget *parent = nullptr);
    // Takes ownership. Without a panel the settings get all the room.
    void setPanel(SettingsPreviewPanel *panel);
    SettingsPreviewPanel *panel() const { return m_panel; }
    Placement placement() const { return m_placement; }

    QSize minimumSizeHint() const override;
    QSize sizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void arrange();

    QScrollArea *const m_settings;
    QScrollArea *m_panelArea;
    QPushButton *m_unfold;
    SettingsPreviewPanel *m_panel = nullptr;
    Placement m_placement = NoPanel;
};

}

#endif
