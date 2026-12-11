/*****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#ifndef TERRIKON_SURFACE_STYLE_EDITOR_HPP
#define TERRIKON_SURFACE_STYLE_EDITOR_HPP

#include <QDialog>
#include <QJsonObject>
#include <QPixmap>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QDialogButtonBox;
class SurfaceStyleRegistry;
struct SurfaceStyle;

namespace SurfaceStylePreview
{
// A player panel in `style` over a bright, busy picture (the hardest case
// for legibility). `strength` is the share of transparency in use (0..1).
QPixmap render(const SurfaceStyle &style, const QSize &size, qreal devicePixelRatio, double strength);
}

// Edits the main parameters of a user style. The file keeps only what
// differs from its base style, so the rest follows the base.
class SurfaceStyleEditor : public QDialog
{
    Q_OBJECT
public:
    // With `editing`, changes the user style `id`; otherwise starts a new
    // style from `id`, which may be built-in.
    SurfaceStyleEditor(SurfaceStyleRegistry *registry, const QString &id, bool editing, QWidget *parent);

    QString savedId() const { return m_savedId; }
    QJsonObject document() const;

private:
    enum Material { Solid, SeeThrough, Glass };

    QPushButton *colorButton(QColor *color, const QString &title);
    void showColor(QPushButton *button, const QColor &color);
    void refresh();
    void save();

    SurfaceStyleRegistry *m_registry;
    QString m_id;
    QString m_savedId;
    QString m_base;
    QJsonObject m_baseValues;

    QColor m_surface, m_notice, m_text, m_secondaryText, m_tint;
    QLineEdit *m_name;
    QComboBox *m_material;
    QPushButton *m_tintButton;
    QSlider *m_tintOpacity, *m_band, *m_displacement, *m_highlight, *m_outline;
    QSpinBox *m_radius;
    QLabel *m_preview, *m_contrast;
    QDialogButtonBox *m_buttons;
    QList<QWidget *> m_glassControls;
};

#endif
