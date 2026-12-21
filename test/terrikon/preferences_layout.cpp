// SPDX-License-Identifier: GPL-2.0-or-later

#include "ui_sprefs_interface.h"
#include "dialogs/preferences/preferences_geometry.hpp"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QScreen>
#include <QRadioButton>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QToolButton>
#include <QTest>

#include <cassert>

namespace
{

void process()
{
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
}

void fitDialog(QScreen *primary, QScreen *left)
{
    const QRect work = primary->availableGeometry();
    assert(work == QRect(0, 0, 1024, 728));
    QDialog dialog;
    dialog.show();
    process();
    assert(!dialog.windowHandle()->frameMargins().isNull());

    dialog.setGeometry(90, -24, 850, 755);
    assert(!work.contains(dialog.frameGeometry()));
    const auto saved = dialog.saveGeometry();
    assert(dialog.restoreGeometry(saved));
    prefs::fitWindow(dialog, work, true);
    assert(work.contains(dialog.frameGeometry()));

    dialog.setGeometry(88, 46, 800, 600);
    const auto valid = dialog.geometry();
    assert(dialog.restoreGeometry(dialog.saveGeometry()));
    prefs::fitWindow(dialog, work, true);
    assert(dialog.geometry() == valid);

    const QRect secondary = left->availableGeometry();
    assert(secondary.x() < 0 && qFuzzyCompare(left->devicePixelRatio(), 1.5));
    dialog.windowHandle()->setScreen(left);
    dialog.resize(850, 700);
    prefs::fitWindow(dialog, secondary, false);
    assert(secondary.contains(dialog.frameGeometry()));

    dialog.showMaximized();
    process();
    const auto maximum = dialog.geometry();
    prefs::fitWindow(dialog, work, true);
    assert(dialog.isMaximized() && dialog.geometry() == maximum);
}

void exerciseCategoryBar(const QString &assets, bool translated)
{
    QWidget simple;
    auto *layout = new QVBoxLayout(&simple);
    auto *categoryPanel = new QWidget;
    auto *categoryLayout = new QVBoxLayout(categoryPanel);
    categoryLayout->setContentsMargins(1, 1, 1, 1);
    auto *bar = new QWidget;
    auto *flow = new prefs::FlowLayout(bar);
    flow->setSpacing(1);
    categoryLayout->addWidget(bar);
    const QStringList icons{QStringLiteral("interface"), QStringLiteral("audio"),
                            QStringLiteral("video"), QStringLiteral("subtitles"),
                            QStringLiteral("input"), QStringLiteral("hotkeys"),
                            QStringLiteral("medialibrary")};
    const QStringList names = translated
        ? QStringList{QStringLiteral("Интерфейс"), QStringLiteral("Аудио"),
                      QStringLiteral("Видео"), QStringLiteral("Субтитры и OSD"),
                      QStringLiteral("Ввод и кодеки"), QStringLiteral("Горячие клавиши"),
                      QStringLiteral("Медиатека")}
        : QStringList{QStringLiteral("Interface"), QStringLiteral("Audio"),
                      QStringLiteral("Video"), QStringLiteral("Subtitles / OSD"),
                      QStringLiteral("Input / Codecs"), QStringLiteral("Hotkeys"),
                      QStringLiteral("Media Library")};
    QList<QToolButton *> buttons;
    for (qsizetype i = 0; i < icons.size(); ++i)
    {
        auto *button = new QToolButton;
        button->setText(names[i]);
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setIcon(QIcon(assets + QStringLiteral("/spref_") + icons[i] + QStringLiteral(".svg")));
        assert(!button->icon().pixmap(QSize(48, 48)).isNull());
        button->setIconSize(QSize(48, 48));
        button->setMinimumWidth(40 + button->iconSize().width());
        button->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Minimum);
        flow->addWidget(button);
        buttons.append(button);
    }

    auto *pages = new QStackedWidget;
    pages->setContentsMargins(6, 0, 0, 3);
    auto *page = new QWidget;
    auto *pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(3, 3, 3, 3);
    auto *title = new QLabel(translated ? QStringLiteral("Настройки интерфейса")
                                      : QStringLiteral("Interface Settings"));
    pageLayout->addWidget(title);
    auto *divider = new QFrame;
    divider->setFrameShape(QFrame::HLine);
    pageLayout->addWidget(divider);
    auto *view = new QScrollArea;
    view->setWidgetResizable(true);
    view->setWidget(new QLabel(QStringLiteral("Short settings page")));
    pageLayout->addWidget(view, 1);
    pages->addWidget(page);
    layout->setContentsMargins(0, 0, 0, 0);
    prefs::layoutSimplePanels(*layout, *categoryPanel, *pages);

    simple.show();
    for (const auto &size : {QSize(850, 700), QSize(460, 510), QSize(850, 620)})
    {
        simple.resize(size);
        process();
        int buttonsBottom = 0;
        for (const auto *button : buttons)
        {
            assert(bar->rect().contains(button->geometry()));
            buttonsBottom = std::max(buttonsBottom, button->mapTo(&simple, QPoint(0, button->height())).y());
        }
        const int titleGap = title->mapTo(&simple, QPoint()).y() - buttonsBottom;
        const int expectedGap = categoryLayout->contentsMargins().bottom()
                              + layout->spacing() + pages->contentsMargins().top()
                              + pageLayout->contentsMargins().top();
        qInfo() << "Category gap" << size << titleGap << "(margins and spacing:" << expectedGap << ')';
        assert(titleGap == expectedGap);
        assert((buttons.first()->y() != buttons.last()->y()) == (size.width() < 850));
    }
}

void exerciseForm(const QString &assets, const QSize &size, bool translated)
{
    QDialog dialog;
    auto *shell = new QGridLayout(&dialog);
    auto *scroller = new QScrollArea;
    scroller->setFrameShape(QFrame::NoFrame);
    scroller->setWidgetResizable(true);
    auto *panel = new QWidget;
    Ui::SPrefsInterface ui;
    ui.setupUi(panel);
    prefs::reflowInterface(ui, *panel);

    ui.modernImage->setIcon(QIcon(assets + QStringLiteral("/sample_minimal.png")));
    ui.classicImage->setIcon(QIcon(assets + QStringLiteral("/sample_complete.png")));
    ui.skinImage->setIcon(QIcon(assets + QStringLiteral("/sample_skins.png")));
    assert(!ui.modernImage->icon().isNull() && !ui.skinImage->icon().isNull());

    auto &cards = *ui.playerStyleList;
    cards.setViewMode(QListView::IconMode);
    cards.setResizeMode(QListView::Adjust);
    cards.setWrapping(true);
    cards.setGridSize({152, 120});
    cards.setMinimumHeight(248);
    prefs::fitStyleCards(cards);
    for (int i = 0; i < 8; ++i)
        cards.addItem(QStringLiteral("Style %1").arg(i + 1));

    auto *group = new QGroupBox(translated ? QStringLiteral("Совместимость")
                                          : QStringLiteral("Compatibility"), panel);
    auto *rows = new QFormLayout(group);
    rows->setRowWrapPolicy(QFormLayout::WrapLongRows);
    rows->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
    auto *label = new QLabel(translated
        ? QStringLiteral("Выбран программный видеовыход. Драйвер VirtualBox может приводить к сбою в Windows 7.")
        : QStringLiteral("GDI video output was chosen automatically. The VirtualBox OpenGL driver can crash on Windows 7."));
    label->setWordWrap(true);
    auto *combo = new QComboBox;
    combo->addItems(translated ? QStringList{QStringLiteral("Автоматически"), QStringLiteral("Не применять обходной путь")}
                               : QStringList{QStringLiteral("Automatic"), QStringLiteral("Do not apply workaround")});
    rows->addRow(label, combo);
    ui.verticalLayout->insertWidget(ui.verticalLayout->count() - 1, group);

    if (translated)
    {
        ui.oneInstanceFromFile->setText(QStringLiteral(
            "Разрешать только один запущенный экземпляр проигрывателя при открытии файлов из диспетчера файлов"));
        ui.assoButton->setText(QStringLiteral("Установить сопоставления типов файлов…"));
        for (auto *button : {ui.playerStyleDuplicate, ui.playerStyleEdit, ui.playerStyleImport,
                             ui.playerStyleExport, ui.playerStyleDelete})
            button->setText(QStringLiteral("Изменить выбранный стиль…"));
        QFont large = panel->font();
        large.setPixelSize(20);
        panel->setFont(large);
    }

    scroller->setWidget(panel);
    shell->addWidget(scroller, 0, 0, 1, 2);
    auto *types = new QGroupBox(translated ? QStringLiteral("Показывать настройки")
                                           : QStringLiteral("Show settings"));
    auto *typeLayout = new prefs::FlowLayout(types);
    typeLayout->setContentsMargins(3, 3, 3, 3);
    for (const auto &name : translated
             ? QStringList{QStringLiteral("Основные"), QStringLiteral("Все, по модулям"), QStringLiteral("Все, списком")}
             : QStringList{QStringLiteral("Main"), QStringLiteral("All, by module"), QStringLiteral("All, as a list")})
        typeLayout->addWidget(new QRadioButton(name));
    auto *actions = new QDialogButtonBox;
    actions->addButton(translated ? QStringLiteral("Со&хранить") : QStringLiteral("&Save"),
                       QDialogButtonBox::AcceptRole);
    actions->addButton(translated ? QStringLiteral("&Отмена") : QStringLiteral("&Cancel"),
                       QDialogButtonBox::RejectRole);
    actions->addButton(translated ? QStringLiteral("&Сбросить настройки") : QStringLiteral("&Reset Preferences"),
                       QDialogButtonBox::ResetRole);
    auto *footer = new QWidget;
    prefs::layoutFooter(*footer, *types, *actions);
    shell->addWidget(footer, 1, 0, 1, 2);
    if (translated)
        dialog.setFont(panel->font());
    dialog.resize(size);
    dialog.show();
    process();

    qInfo() << "Form" << size << dialog.size() << (translated ? "RU" : "EN");
    assert(dialog.size() == size);
    assert(scroller->horizontalScrollBarPolicy() == Qt::ScrollBarAsNeeded);
    assert(scroller->horizontalScrollBar()->maximum() == 0);
    assert(scroller->verticalScrollBar()->maximum() > 0);
    assert(panel->width() <= scroller->viewport()->width());
    assert(footer->rect().contains(actions->geometry()));
    if (translated)
        assert(actions->y() > types->y());
    assert(ui.playerStyleActions->layout()->indexOf(ui.playerStyleImport) >= 0);
    assert(ui.assoButton->width() >= ui.assoButton->sizeHint().width());
    if (translated)
    {
        assert(ui.oneInstanceFromFile->width() < ui.oneInstanceFromFile->sizeHint().width());
        assert(ui.oneInstanceFromFile->height() > ui.oneInstanceFromFile->sizeHint().height());
        assert(ui.skinChoice->y() > ui.modernChoice->y());
    }
    else if (size.width() >= 1024)
    {
        assert(ui.modernChoice->y() == ui.classicChoice->y());
        assert(ui.modernChoice->y() == ui.skinChoice->y());
    }

    const QList<QWidget *> controls{ui.modernImage, ui.classicImage, ui.skinImage,
                            ui.playerStyleDuplicate, ui.playerStyleEdit, ui.playerStyleImport,
                            ui.playerStyleExport, ui.playerStyleDelete, ui.oneInstanceFromFile,
                            ui.assoButton, combo};
    for (QWidget *widget : controls)
    {
        scroller->ensureWidgetVisible(widget, 0, 0);
        process();
        const QRect mapped(widget->mapTo(scroller->viewport(), QPoint()), widget->size());
        assert(scroller->viewport()->rect().contains(mapped));
        assert(widget->focusPolicy() != Qt::NoFocus);
    }

    if (translated)
    {
        scroller->ensureWidgetVisible(ui.oneInstanceFromFile, 0, 0);
        process();
        const auto before = ui.oneInstanceFromFile->isChecked();
        QTest::mouseClick(ui.oneInstanceFromFile, Qt::LeftButton, Qt::NoModifier,
                          QPoint(28, ui.oneInstanceFromFile->height() - 4));
        assert(ui.oneInstanceFromFile->isChecked() != before);
    }

    scroller->verticalScrollBar()->setValue(0);
    prefs::revealGroup(*scroller, *group);
    process();
    assert(scroller->verticalScrollBar()->value() > 0);
    assert(scroller->viewport()->rect().contains(group->mapTo(scroller->viewport(), QPoint())));
    assert(!dialog.grab().isNull());
}

}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    assert(app.arguments().size() == 2);
    const auto screens = app.screens();
    assert(screens.size() == 2);
    const auto left = std::find_if(screens.begin(), screens.end(),
        [](QScreen *s) { return s->geometry().x() < 0; });
    assert(left != screens.end());
    auto *primary = screens.front() == *left ? screens.back() : screens.front();
    qInfo() << primary->name() << primary->availableGeometry() << (*left)->name()
            << (*left)->availableGeometry() << (*left)->devicePixelRatio();
    fitDialog(primary, *left);
    for (const auto &style : {QStringLiteral("Fusion"), QStringLiteral("Windows")})
    {
        assert(QStyleFactory::keys().contains(style, Qt::CaseInsensitive));
        app.setStyle(style);
        exerciseCategoryBar(app.arguments()[1], false);
        exerciseCategoryBar(app.arguments()[1], true);
        exerciseForm(app.arguments()[1], QSize(1024, 690), false);
        exerciseForm(app.arguments()[1], QSize(660, 510), true);
    }
    qInfo("Preferences: frame, restored/secondary geometry, narrow translated form and Details passed");
}
