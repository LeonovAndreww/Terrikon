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
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "surface_style_editor.hpp"

#include "qt.hpp"
#include "style/surface_style_registry.hpp"

#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

namespace
{
QImage backdrop(const QSize &size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient sky(0, 0, size.width(), 0);
    sky.setColorAt(0, QColor(0xe3, 0xe4, 0xef));
    sky.setColorAt(0.5, QColor(0xf4, 0xd3, 0x93));
    sky.setColorAt(1, QColor(0xa8, 0xd8, 0xdb));
    p.fillRect(image.rect(), sky);
    static const QColor stripes[] = {"#726994", "#cf693b", "#547986", "#a68579", "#637856", "#7c617e"};
    const qreal unit = size.width() / 6.0;
    p.setPen(Qt::NoPen);
    p.setOpacity(0.68);
    for (int i = 0; i < 6; ++i)
    {
        p.save();
        p.translate(unit * (i + 0.3), size.height() * 0.15);
        p.rotate(12);
        p.setBrush(stripes[i]);
        p.drawRoundedRect(QRectF(0, 0, unit * 0.75, size.height() * 1.2), unit * 0.12, unit * 0.12);
        p.restore();
    }
    return image;
}

QImage blurred(const QImage &image)
{
    // Two smooth rescales approximate the material's wide blur.
    const QSize small(std::max(1, image.width() / 12), std::max(1, image.height() / 12));
    return image.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                .scaled(image.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QJsonValue rounded(double value)
{
    return std::round(value * 100) / 100;
}

QIcon swatch(const QColor &color)
{
    QPixmap pixmap(16, 16);
    pixmap.fill(color);
    QPainter painter(&pixmap);
    painter.setPen(QColor(0, 0, 0, 110));
    painter.drawRect(pixmap.rect().adjusted(0, 0, -1, -1));
    return QIcon(pixmap);
}
}

QPixmap SurfaceStylePreview::render(const SurfaceStyle &style, const QSize &size, qreal dpr, double strength)
{
    const QSize pixels = size * dpr;
    QImage canvas = backdrop(pixels);
    const qreal unit = dpr * std::max(0.45, size.width() / 320.0);
    const QRectF panel(pixels.width() * 0.09, pixels.height() * 0.14,
                       pixels.width() * 0.82, pixels.height() * 0.72);
    QPainterPath shape;
    shape.addRoundedRect(panel, style.radius * unit, style.radius * unit);

    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.save();
    p.setClipPath(shape);
    if (style.glass && strength > 0)
    {
        // Same composition as PlayerFrost.frag: tint over the blurred scene,
        // then towards the opaque surface color as transparency goes down.
        p.drawImage(0, 0, blurred(canvas));
        p.fillPath(shape, style.tint);
        QColor fallback = style.surfaceColor;
        fallback.setAlphaF(1 - strength);
        p.fillPath(shape, fallback);
        if (style.highlight > 0 && style.band > 0)
        {
            QLinearGradient light(panel.topLeft(), panel.center());
            light.setColorAt(0, QColor::fromRgbF(1, 1, 1, std::min(1.0, style.highlight * strength * 2)));
            light.setColorAt(0.6, QColor::fromRgbF(1, 1, 1, 0));
            p.setPen(QPen(QBrush(light), std::max(1.0, style.band * unit / 4)));
            p.setBrush(Qt::NoBrush);
            p.drawPath(shape);
        }
    }
    else
    {
        QColor fill = style.surfaceColor;
        if (style.followsOpacity)
            fill.setAlphaF(1 - strength * (1 - 0.94 * 0.8));
        p.fillPath(shape, fill);
    }
    p.restore();
    p.setPen(QPen(QColor::fromRgbF(1, 1, 1, style.outline), dpr));
    p.setBrush(Qt::NoBrush);
    p.drawPath(shape);

    // Content: a title, a secondary line, selected and plain options.
    const qreal pad = panel.width() * 0.08;
    QFont font;
    font.setPixelSize(std::max(7, int(panel.height() * 0.15)));
    font.setWeight(QFont::DemiBold);
    p.setFont(font);
    p.setPen(style.primaryText);
    const QRectF title(panel.left() + pad, panel.top() + pad * 0.7, panel.width() - 2 * pad, panel.height() * 0.24);
    p.drawText(title, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Aa"));
    font.setWeight(QFont::Normal);
    font.setPixelSize(std::max(6, int(panel.height() * 0.11)));
    p.setFont(font);
    p.setPen(style.secondaryText);
    const QRectF line(title.left(), title.bottom(), title.width(), panel.height() * 0.18);
    p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("1:24 · 48 kHz"));

    const qreal chipHeight = panel.height() * 0.2;
    const qreal chipWidth = (panel.width() - 2 * pad - 2 * pad * 0.4) / 3;
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 3; ++i)
    {
        const QRectF chip(panel.left() + pad + i * (chipWidth + pad * 0.4),
                          panel.bottom() - pad * 0.7 - chipHeight, chipWidth, chipHeight);
        QColor fill = style.primaryText;
        if (i > 0)
            fill.setAlphaF(i == 1 ? style.optionHover : style.optionFill);
        p.setBrush(fill);
        p.drawRoundedRect(chip, chipHeight / 2, chipHeight / 2);
    }
    p.end();
    QPixmap result = QPixmap::fromImage(canvas);
    result.setDevicePixelRatio(dpr);
    return result;
}

SurfaceStyleEditor::SurfaceStyleEditor(SurfaceStyleRegistry *registry, const QString &id, bool editing,
                                       QWidget *parent)
    : QDialog(parent)
    , m_registry(registry)
{
    const auto &catalog = registry->catalog();
    const SurfaceStyle &source = catalog.effective(id);
    // A copy of a user style takes its values but not its existence as a
    // base: deleting the original must not break the copy.
    m_base = editing || !source.builtin ? source.base : source.id;
    if (m_base.isEmpty())
        m_base = source.id;
    m_baseValues = catalog.effective(m_base).resolved;
    if (editing)
        m_id = source.id;

    setWindowTitle(editing ? qtr("Edit player style") : qtr("New player style"));
    setObjectName(QStringLiteral("surfaceStyleEditor"));

    m_surface = source.surfaceColor;
    m_notice = source.noticeColor;
    m_text = source.primaryText;
    m_secondaryText = source.secondaryText;
    m_tint = source.glass ? source.tint : source.surfaceColor.darker(130);
    if (!source.glass)
        m_tint.setAlphaF(0.72);

    m_name = new QLineEdit(editing ? source.name() : qtr("%1 (mine)").arg(source.name(QLocale().name())), this);
    m_name->setObjectName(QStringLiteral("styleName"));
    m_material = new QComboBox(this);
    m_material->setObjectName(QStringLiteral("styleMaterial"));
    m_material->addItem(qtr("Solid"), Solid);
    m_material->addItem(qtr("See-through (follows the player opacity)"), SeeThrough);
    m_material->addItem(qtr("Glass"), Glass);
    m_material->setCurrentIndex(source.glass ? Glass : source.followsOpacity ? SeeThrough : Solid);

    const auto slider = [this](const char *name, int maximum, int value) {
        auto *s = new QSlider(Qt::Horizontal, this);
        s->setObjectName(QLatin1String(name));
        s->setRange(0, maximum);
        s->setValue(value);
        connect(s, &QSlider::valueChanged, this, &SurfaceStyleEditor::refresh);
        return s;
    };
    m_tintOpacity = slider("styleTintOpacity", 100, std::lround(m_tint.alphaF() * 100));
    m_band = slider("styleBand", 40, std::lround(source.glass ? source.band : 15));
    m_displacement = slider("styleDisplacement", 20, std::lround(source.glass ? source.displacement : 7));
    m_highlight = slider("styleHighlight", 100, std::lround((source.glass ? source.highlight : 0.14) * 100));
    m_outline = slider("styleOutline", 100, std::lround(source.outline * 100));
    m_radius = new QSpinBox(this);
    m_radius->setObjectName(QStringLiteral("styleRadius"));
    m_radius->setRange(0, 32);
    m_radius->setSuffix(qtr(" px"));
    m_radius->setValue(std::lround(source.radius));

    auto *form = new QFormLayout;
    form->addRow(qtr("Name:"), m_name);
    form->addRow(qtr("Material:"), m_material);
    form->addRow(qtr("Panel color:"), colorButton(&m_surface, qtr("Panel color")));
    form->addRow(qtr("Text color:"), colorButton(&m_text, qtr("Text color")));
    form->addRow(qtr("Secondary text:"), colorButton(&m_secondaryText, qtr("Secondary text color")));
    m_tintButton = colorButton(&m_tint, qtr("Glass tint"));
    form->addRow(qtr("Glass tint:"), m_tintButton);
    form->addRow(qtr("Tint strength:"), m_tintOpacity);
    form->addRow(qtr("Edge refraction:"), m_displacement);
    form->addRow(qtr("Refraction width:"), m_band);
    form->addRow(qtr("Edge highlight:"), m_highlight);
    form->addRow(qtr("Rim:"), m_outline);
    form->addRow(qtr("Corner radius:"), m_radius);
    for (QWidget *field : {static_cast<QWidget *>(m_tintButton), static_cast<QWidget *>(m_tintOpacity),
                           static_cast<QWidget *>(m_displacement), static_cast<QWidget *>(m_band),
                           static_cast<QWidget *>(m_highlight)})
        m_glassControls << field << form->labelForField(field);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("stylePreview"));
    m_preview->setFixedSize(320, 200);
    m_contrast = new QLabel(this);
    m_contrast->setObjectName(QStringLiteral("styleContrast"));
    m_contrast->setWordWrap(true);
    m_contrast->setMaximumWidth(320);
    auto *side = new QVBoxLayout;
    side->addWidget(m_preview);
    side->addWidget(m_contrast);
    side->addStretch();

    m_buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(m_buttons, &QDialogButtonBox::accepted, this, &SurfaceStyleEditor::save);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *columns = new QHBoxLayout;
    columns->addLayout(form, 1);
    columns->addSpacing(16);
    columns->addLayout(side);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(columns);
    layout->addWidget(m_buttons);

    connect(m_name, &QLineEdit::textChanged, this, &SurfaceStyleEditor::refresh);
    connect(m_material, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SurfaceStyleEditor::refresh);
    connect(m_radius, QOverload<int>::of(&QSpinBox::valueChanged), this, &SurfaceStyleEditor::refresh);
    refresh();
}

QPushButton *SurfaceStyleEditor::colorButton(QColor *color, const QString &title)
{
    auto *button = new QPushButton(this);
    button->setAccessibleName(title);
    showColor(button, *color);
    connect(button, &QPushButton::clicked, this, [this, button, color, title] {
        const QColor chosen = QColorDialog::getColor(*color, this, title);
        if (!chosen.isValid())
            return;
        const double alpha = color->alphaF();
        // Most styles show notices in the panel color: keep them together.
        if (color == &m_surface && m_notice.rgb() == m_surface.rgb())
            m_notice = chosen;
        *color = chosen;
        color->setAlphaF(alpha);
        showColor(button, *color);
        refresh();
    });
    return button;
}

void SurfaceStyleEditor::showColor(QPushButton *button, const QColor &color)
{
    button->setIcon(swatch(color.rgb()));
    button->setText(color.name().toUpper());
}

QJsonObject SurfaceStyleEditor::document() const
{
    const auto material = static_cast<Material>(m_material->currentData().toInt());
    const QJsonObject full {
        {QStringLiteral("surface"), QJsonObject {
            {QStringLiteral("color"), m_surface.name()},
            {QStringLiteral("followsOpacity"), material == SeeThrough},
            {QStringLiteral("outline"), rounded(m_outline->value() / 100.)},
            {QStringLiteral("radius"), m_radius->value()},
            {QStringLiteral("compactRadius"), std::max(0, m_radius->value() - 2)},
        }},
        {QStringLiteral("notice"), QJsonObject {{QStringLiteral("color"), m_notice.name()}}},
        {QStringLiteral("glass"), material != Glass ? QJsonValue(QJsonValue::Null) : QJsonObject {
            {QStringLiteral("tint"), m_tint.name()},
            {QStringLiteral("tintOpacity"), rounded(m_tintOpacity->value() / 100.)},
            {QStringLiteral("band"), m_band->value()},
            {QStringLiteral("displacement"), m_displacement->value()},
            {QStringLiteral("highlight"), rounded(m_highlight->value() / 100.)},
        }},
        {QStringLiteral("text"), QJsonObject {
            {QStringLiteral("primary"), m_text.name()},
            {QStringLiteral("secondary"), m_secondaryText.name()},
        }},
    };

    // Keep only what differs from the base, so the rest follows it.
    QJsonObject result {
        {QStringLiteral("schema"), SurfaceStyle::schemaVersion},
        {QStringLiteral("name"), m_name->text().trimmed()},
        {QStringLiteral("base"), m_base},
    };
    for (auto section = full.begin(); section != full.end(); ++section)
    {
        const QJsonValue inherited = m_baseValues.value(section.key());
        if (!section.value().isObject() || !inherited.isObject())
        {
            if (section.value() != inherited && !(section.value().isNull() && inherited.isUndefined()))
                result.insert(section.key(), section.value());
            continue;
        }
        QJsonObject changed;
        const QJsonObject values = section.value().toObject(), base = inherited.toObject();
        for (auto it = values.begin(); it != values.end(); ++it)
            if (it.value() != base.value(it.key())
                && !(it.value().isDouble() && std::abs(it.value().toDouble() - base.value(it.key()).toDouble()) < 1e-9))
                changed.insert(it.key(), it.value());
        if (!changed.isEmpty())
            result.insert(section.key(), changed);
    }
    return result;
}

void SurfaceStyleEditor::refresh()
{
    const bool glass = m_material->currentData().toInt() == Glass;
    for (QWidget *w : std::as_const(m_glassControls))
        if (w)
            w->setEnabled(glass);
    m_tint.setAlphaF(m_tintOpacity->value() / 100.);

    QString error;
    const QString probeId = m_id.isEmpty() ? QStringLiteral("new-style") : m_id;
    const auto style = m_registry->catalog().check(probeId, document(), &error);
    const SurfaceStyle shown = style ? *style : m_registry->catalog().effective(m_base);
    m_preview->setPixmap(SurfaceStylePreview::render(shown, m_preview->size(), devicePixelRatioF(), 1));
    if (style)
        m_contrast->setText(qtr("Text contrast: %1:1 (at least 4.5:1 is needed).")
                            .arg(style->minimumContrast(), 0, 'f', 1));
    else
        m_contrast->setText(qtr("Cannot be saved: %1.").arg(error));
    m_buttons->button(QDialogButtonBox::Save)->setEnabled(style.has_value() && !m_name->text().trimmed().isEmpty());
}

void SurfaceStyleEditor::save()
{
    const QString id = m_id.isEmpty() ? m_registry->freeId(m_name->text()) : m_id;
    QString error;
    if (!m_registry->save(id, document(), &error))
    {
        QMessageBox::warning(this, windowTitle(), qtr("The style could not be saved: %1.").arg(error));
        return;
    }
    m_savedId = id;
    accept();
}
