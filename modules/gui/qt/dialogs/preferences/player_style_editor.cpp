// SPDX-License-Identifier: GPL-2.0-or-later
#include "player_style_editor.hpp"
#include "terrikon/player_styles.hpp"
#include "qt.hpp"

#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QJsonArray>
#include <QLabel>
#include <QPixmap>
#include <cmath>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>

namespace
{
void setColorButton(QPushButton &button, const QColor &color)
{
    button.setText(color.name().toUpper());
    QPixmap swatch(16, 16);
    swatch.fill(color);
    button.setIcon(QIcon(swatch));
}
}

QString editPlayerStyle(QWidget *parent, Terrikon::PlayerStyles &catalog,
                        const QString &selectedId, bool duplicate)
{
    const auto entry = catalog.style(selectedId);
    if (!duplicate && entry.builtin)
        return {};
    const auto baseId = duplicate ? entry.id : entry.parent;
    const auto base = catalog.style(baseId);

    QDialog dialog(parent);
    dialog.setWindowTitle(duplicate ? qtr("Create player style") : qtr("Edit player style"));
    dialog.setMinimumWidth(370);
    auto *form = new QFormLayout(&dialog);
    auto *name = new QLineEdit(duplicate ? qtr("%1 copy").arg(entry.name) : entry.name, &dialog);
    name->setObjectName(QStringLiteral("playerStyleName"));
    name->setMaxLength(64);
    form->addRow(qtr("&Name:"), name);
    auto *parentLabel = new QLabel(base.name, &dialog);
    parentLabel->setTextFormat(Qt::PlainText);
    form->addRow(qtr("Based on:"), parentLabel);

    auto *mode = new QComboBox(&dialog);
    mode->addItem(qtr("Classic"), QStringLiteral("classic"));
    mode->addItem(qtr("Mono"), QStringLiteral("mono"));
    mode->addItem(qtr("Glass"), QStringLiteral("glass"));
    mode->setCurrentIndex(entry.style.mode);
    form->addRow(qtr("&Material:"), mode);

    auto *tint = new QPushButton(&dialog);
    auto *fallback = new QPushButton(&dialog);
    QColor tintColor = entry.style.tint;
    QColor fallbackColor = entry.style.fallback;
    setColorButton(*tint, tintColor);
    setColorButton(*fallback, fallbackColor);
    form->addRow(qtr("&Tint:"), tint);
    form->addRow(qtr("&Opaque fallback:"), fallback);

    auto *opacity = new QDoubleSpinBox(&dialog);
    opacity->setRange(0, 100);
    opacity->setDecimals(1);
    opacity->setValue(tintColor.alphaF() * 100);
    opacity->setSuffix(QStringLiteral(" %"));
    form->addRow(qtr("Tint opa&city:"), opacity);

    auto *radius = new QDoubleSpinBox(&dialog);
    radius->setRange(2, 32);
    radius->setDecimals(1);
    radius->setValue(entry.style.radius);
    radius->setSuffix(QStringLiteral(" px"));
    form->addRow(qtr("&Corner radius:"), radius);

    auto *sample = new QLabel(qtr("Playback notice  ·  00:42"), &dialog);
    sample->setAlignment(Qt::AlignCenter);
    sample->setMinimumHeight(50);
    form->addRow(sample);
    auto *error = new QLabel(&dialog);
    error->setTextFormat(Qt::PlainText);
    error->setWordWrap(true);
    form->addRow(error);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);

    const auto surface = [&] {
        auto overrides = entry.style.surface();
        const auto inherited = base.style.surface();
        overrides.insert(QStringLiteral("mode"), mode->currentData().toString());
        if (tintColor != entry.style.tint || std::abs(opacity->value() - entry.style.tint.alphaF() * 100) > .051)
            overrides.insert(QStringLiteral("tint"), QJsonArray{
                tintColor.redF(), tintColor.greenF(), tintColor.blueF(), opacity->value() / 100});
        overrides.insert(QStringLiteral("fallback"), fallbackColor.name());
        if (std::abs(radius->value() - entry.style.radius) > .051)
            overrides.insert(QStringLiteral("radius"), radius->value());
        for (auto it = inherited.constBegin(); it != inherited.constEnd(); ++it)
            if (overrides.value(it.key()) == it.value())
                overrides.remove(it.key());
        return overrides;
    };
    const auto preview = [&] {
        const bool glass = mode->currentData() == QStringLiteral("glass");
        tint->setEnabled(glass);
        fallback->setEnabled(glass);
        opacity->setEnabled(glass);
        Terrikon::PlayerStyle ignored;
        QString message;
        const bool valid = catalog.parseSurface(surface(), base.style, ignored, message);
        error->setText(message);
        buttons->button(QDialogButtonBox::Save)->setEnabled(valid && !name->text().trimmed().isEmpty());
        // The sample uses the solid material against a neutral dialog. Choosing
        // the finished style previews the actual backdrop on the player.
        sample->setStyleSheet(QStringLiteral("color:#ffffff;background:%1;border-radius:%2px")
            .arg(glass ? fallbackColor.name() : QStringLiteral("#181818")).arg(radius->value()));
    };
    const auto picker = [&](QPushButton *button, QColor *color) {
        QObject::connect(button, &QPushButton::clicked, &dialog, [&, button, color] {
            QColor next = QColorDialog::getColor(*color, &dialog, qtr("Choose material color"));
            if (!next.isValid())
                return;
            next.setAlphaF(color->alphaF());
            *color = next;
            setColorButton(*button, next);
            preview();
        });
    };
    picker(tint, &tintColor);
    picker(fallback, &fallbackColor);
    QObject::connect(name, &QLineEdit::textChanged, &dialog, preview);
    QObject::connect(mode, &QComboBox::currentIndexChanged, &dialog, preview);
    QObject::connect(radius, &QDoubleSpinBox::valueChanged, &dialog, preview);
    QObject::connect(opacity, &QDoubleSpinBox::valueChanged, &dialog, preview);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QString saved;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        QString message;
        saved = catalog.saveStyle(duplicate ? QString{} : entry.id, name->text(),
                                  baseId, surface(), message);
        if (saved.isEmpty())
            error->setText(message);
        else
            dialog.accept();
    });
    preview();
    name->selectAll();
    dialog.exec();
    return saved;
}
