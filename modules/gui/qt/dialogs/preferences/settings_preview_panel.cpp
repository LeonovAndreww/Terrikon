// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "settings_preview_panel.hpp"

#include "qt.hpp"
#include "settings_page_model.hpp"
#include "terrikon/settings_preview.hpp"

#include <QBoxLayout>
#include <QCursor>
#include <QHideEvent>
#include <QLabel>
#include <QPainter>
#include <QPolygonF>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>

#include <algorithm>
#include <array>
#include <utility>

namespace prefs
{

// Two captioned pictures, one above the other or side by side, whichever
// makes them larger.
class ComparisonView : public QWidget
{
public:
    explicit ComparisonView(QWidget *parent) : QWidget(parent)
    {
        QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

    using Paint = std::function<QImage(bool after, const QSize &pixels)>;
    // `paint` is empty while the pictures are made elsewhere, see setImages().
    void set(const SettingsPageModel::Comparison &comparison, Paint paint)
    {
        m_comparison = comparison;
        m_paint = std::move(paint);
        if (m_paint)
            m_images = {};
        update();
    }
    void setImages(const QImage &before, const QImage &after)
    {
        m_images = {before, after};
        update();
    }
    QImage image(bool after)
    {
        const auto r = pictures();
        return image(after, r[after].size() * devicePixelRatioF());
    }

    int heightForWidth(int width) const override
    {
        // Enough to recognize the pictures; more when there is room.
        return (width - gap) / 2 * 9 / 16 + captionHeight();
    }
    QSize sizeHint() const override { return {300, heightForWidth(300)}; }
    QSize minimumSizeHint() const override { return {180, heightForWidth(180)}; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const auto r = pictures();
        for (int i = 0; i < count(); ++i)
        {
            const auto &side = i ? m_comparison.after : m_comparison.before;
            const QImage picture = image(i, r[i].size() * devicePixelRatioF());
            if (!picture.isNull())
                painter.drawImage(r[i], picture);
            // The chosen side has a thick frame and a tick, not only a colour.
            const int line = side.chosen ? 3 : 1;
            painter.setPen(QPen(palette().color(side.chosen ? QPalette::Highlight : QPalette::WindowText),
                                line, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(QRectF(r[i]).adjusted(line / 2., line / 2., -line / 2., -line / 2.));

            QFont font = this->font();
            font.setBold(side.chosen);
            painter.setFont(font);
            painter.setPen(palette().color(QPalette::WindowText));
            const QRect area(r[i].x(), r[i].bottom() + 1, r[i].width(), captionHeight());
            const int tick = side.chosen && count() > 1 ? fontMetrics().height() : 0;
            const QString caption = QFontMetrics(font).elidedText(side.caption, Qt::ElideRight, area.width() - tick);
            const int width = QFontMetrics(font).horizontalAdvance(caption) + tick;
            const QRect words(area.center().x() - width / 2, area.y(), width, area.height());
            painter.drawText(QStyle::visualRect(layoutDirection(), words, words.adjusted(tick, 0, 0, 0)),
                             Qt::AlignCenter, caption);
            if (tick)
            {
                // Drawn, because not every interface font has this sign.
                const QRectF box = QStyle::visualRect(layoutDirection(), words,
                                                      QRect(words.x(), words.y(), tick, words.height()));
                const qreal s = tick / 4.;
                const QPointF c = box.center() - QPointF(s * .5, 0);
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(QPen(palette().color(QPalette::WindowText), s * .6));
                painter.drawPolyline(QPolygonF{c + QPointF(-s, 0), c + QPointF(-s * .3, s * .8), c + QPointF(s, -s)});
                painter.setRenderHint(QPainter::Antialiasing, false);
            }
        }
    }

private:
    static constexpr int gap = 8;

    int count() const { return m_comparison.after.value.isValid() ? 2 : 1; }
    int captionHeight() const { return fontMetrics().height() + 6; }

    std::array<QRect, 2> pictures() const
    {
        const int text = captionHeight(), n = count();
        const auto fit = [&](int columns, int rows) {
            const int w = (width() - gap * (columns - 1)) / columns;
            const int h = (height() - gap * (rows - 1)) / rows - text;
            return QSize(16, 9).scaled(std::max(w, 16), std::max(h, 9), Qt::KeepAspectRatio);
        };
        const QSize stacked = fit(1, n), beside = fit(n, 1);
        const bool stack = stacked.width() >= beside.width();
        const QSize size = stack ? stacked : beside;
        const int stepX = stack ? 0 : size.width() + gap, stepY = stack ? size.height() + text + gap : 0;
        const int x = (width() - size.width() - (n - 1) * stepX) / 2;
        std::array<QRect, 2> result;
        for (int i = 0; i < 2; ++i)
            result[i] = QStyle::visualRect(layoutDirection(), rect(),
                                           QRect(QPoint(x + i * stepX, i * stepY), size));
        return result;
    }

    QImage image(bool after, const QSize &pixels)
    {
        auto &cached = m_images[after];
        if (m_paint && cached.size() != pixels)
            cached = m_paint(after, pixels);
        return cached;
    }

    SettingsPageModel::Comparison m_comparison;
    Paint m_paint;
    std::array<QImage, 2> m_images;
};

SettingsPreviewPanel::SettingsPreviewPanel(SettingsPageModel *model, terrikon::SettingsPreviewModel *pictures,
                                           std::function<PictureContext()> context, QWidget *parent)
    : QWidget(parent)
    , m_model(model)
    , m_pictures(pictures)
    , m_context(std::move(context))
{
    const auto label = [this] {
        auto *result = new QLabel(this);
        result->setWordWrap(true);
        result->setTextFormat(Qt::PlainText);
        return result;
    };
    m_view = new ComparisonView(this);
    m_name = label();
    QFont font = m_name->font();
    font.setBold(true);
    font.setPointSizeF(font.pointSizeF() * 1.25);
    m_name->setFont(font);
    m_text = label();
    m_applies = label();
    m_default = label();
    m_reset = new QPushButton(qtr("Reset to &default"), this);
    m_reset->setToolTip(qtr("Changes only this setting. Nothing is stored until you save."));

    auto *words = new QVBoxLayout;
    words->addWidget(m_name);
    words->addWidget(m_text);
    words->addWidget(m_applies);
    words->addWidget(m_default);
    words->addWidget(m_reset, 0, Qt::AlignLeading);
    words->addStretch(1);
    m_layout = new QBoxLayout(QBoxLayout::TopToBottom, this);
    m_layout->addWidget(m_view, 3);
    m_layout->addLayout(words, 0);

    connect(m_reset, &QPushButton::clicked, this, [this] {
        if (m_current < 0)
            return;
        // The reset disables this button, which would pass the focus on to
        // whatever comes after the page.
        if (m_reset->hasFocus())
            m_model->control(m_current)->setFocus();
        m_model->reset(m_current);
    });
    connect(m_model, &SettingsPageModel::valueChanged, this, &SettingsPreviewPanel::refresh);
    if (m_pictures)
        connect(m_pictures, &terrikon::SettingsPreviewModel::changed,
                this, &SettingsPreviewPanel::takeModelPictures);

    // Crossing the list with the pointer must not flash every picture.
    m_pointerRest.setSingleShot(true);
    m_pointerRest.setInterval(80);
    connect(&m_pointerRest, &QTimer::timeout, this, [this] { setCurrent(m_pointed); });

    for (int i = 0; i < m_model->count(); ++i)
        for (auto *widget : m_model->widgets(i))
            widget->installEventFilter(this);
    if (m_model->count())
        setCurrent(0);
}

bool SettingsPreviewPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::FocusIn)
    {
        m_pointerRest.stop();
        m_pointerAtFocus = QCursor::pos();
        setCurrent(m_model->indexOf(watched));
    }
    // The list also scrolls under a resting pointer while Tab moves the
    // focus: only a pointer that moved asks for another setting.
    else if (event->type() == QEvent::Enter && QCursor::pos() != m_pointerAtFocus)
    {
        m_pointed = m_model->indexOf(watched);
        m_pointerRest.start();
    }
    else if (event->type() == QEvent::Leave)
        m_pointerRest.stop();
    return QWidget::eventFilter(watched, event);
}

void SettingsPreviewPanel::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange)
        refresh();
}

void SettingsPreviewPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (m_waiting)
        refresh();
}

void SettingsPreviewPanel::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    // The setting can change before the panel is back, and nothing asks for
    // new pictures until then: neither the ones shown nor a late answer count.
    if (event->spontaneous() || m_current < 0 || !SettingPictures::usesModel(m_model->info(m_current).picture))
        return;
    if (m_pictures)
        m_pictures->cancel(m_request);
    m_request = 0;
    m_waiting = true;
    m_view->setImages({}, {});
}

void SettingsPreviewPanel::setCurrent(int row)
{
    if (row < 0 || row == m_current)
        return;
    m_current = row;
    m_view->setImages({}, {}); // they belong to the other setting
    refresh();
}

void SettingsPreviewPanel::setBeside(bool beside)
{
    m_layout->setDirection(beside ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    m_layout->setStretch(1, beside ? 2 : 0);
}

void SettingsPreviewPanel::refresh()
{
    if (m_current < 0)
        return;
    const int row = m_current;
    m_name->setText(m_model->name(row));
    m_text->setText(m_model->text(row));
    m_applies->setText(m_model->appliesText(row));
    QFont font = m_text->font();
    font.setBold(m_model->applies(row) == SettingApplies::Restart);
    m_applies->setFont(font);
    const QVariant plain = m_model->defaultValue(row);
    m_default->setText(plain.isValid() ? qtr("Default: %1").arg(m_model->valueText(row, plain)) : QString());
    m_default->setVisible(plain.isValid());
    m_reset->setVisible(plain.isValid());
    m_reset->setEnabled(m_model->control(row)->isEnabled() && !m_model->isDefault(row));

    const auto picture = m_model->info(row).picture;
    m_waiting = SettingPictures::usesModel(picture);
    if (!m_waiting && m_pictures)
        m_pictures->cancel(m_request);
    // Some settings are only about words, files or addresses.
    m_view->setVisible(picture != SettingPicture::None);
    if (picture == SettingPicture::None)
        return;
    const auto comparison = m_model->comparison(row);
    m_view->setAccessibleName(m_model->name(row));
    m_view->setAccessibleDescription(comparison.after.value.isValid()
        ? comparison.before.caption + QStringLiteral(" / ") + comparison.after.caption : comparison.before.caption);
    if (m_waiting)
    {
        m_view->set(comparison, {});
        // A hidden page must not take the model from the one on screen.
        if (m_pictures && isVisible())
            m_request = SettingPictures::request(*m_pictures, picture, comparison.before.picture,
                                                 comparison.after.picture, m_context());
        return;
    }
    m_view->set(comparison, [this, picture, comparison](bool after, const QSize &pixels) {
        return SettingPictures::paint(picture, (after ? comparison.after : comparison.before).picture,
                                      m_context(), pixels);
    });
}

void SettingsPreviewPanel::takeModelPictures()
{
    const auto result = m_pictures->result();
    if (!m_waiting || !result.request || result.request != m_request)
        return;
    m_waiting = false;
    m_view->setImages(result.before, result.after);
}

QImage SettingsPreviewPanel::picture(bool after) const
{
    return m_view->image(after);
}

SettingsSplit::SettingsSplit(QScrollArea *settings, QWidget *parent)
    : QWidget(parent)
    , m_settings(settings)
    , m_panelArea(new QScrollArea(this))
    , m_unfold(new QPushButton(qtr("Show preview"), this))
{
    m_settings->setParent(this);
    m_panelArea->setWidgetResizable(true);
    m_panelArea->setFrameStyle(QFrame::NoFrame);
    m_panelArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_panelArea->setFocusPolicy(Qt::NoFocus);
    m_panelArea->hide();
    m_unfold->setCheckable(true);
    m_unfold->hide();
    connect(m_unfold, &QPushButton::toggled, this, &SettingsSplit::arrange);
}

void SettingsSplit::setPanel(SettingsPreviewPanel *panel)
{
    delete m_panelArea->takeWidget();
    m_panel = panel;
    if (panel)
        m_panelArea->setWidget(panel);
    arrange();
}

QSize SettingsSplit::minimumSizeHint() const
{
    return m_settings->minimumSizeHint();
}

QSize SettingsSplit::sizeHint() const
{
    return m_settings->sizeHint();
}

void SettingsSplit::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    arrange();
}

void SettingsSplit::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    arrange();
}

void SettingsSplit::arrange()
{
    constexpr int gap = 8;
    // In lines of text, so that a larger font folds the panel earlier.
    const int unit = fontMetrics().height();
    const int panelWidth = std::clamp(width() * 2 / 5, 17 * unit, 34 * unit);
    const int listWidth = m_settings->widget()->minimumSizeHint().width()
                        + style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, this);

    m_placement = !m_panel ? NoPanel
                : height() < 16 * unit ? Folded
                : width() - panelWidth - gap >= std::max(listWidth, 26 * unit) ? Right
                : height() < 21 * unit ? Folded : Below;
    const bool folded = m_placement == Folded;
    const bool open = m_placement == Right || m_placement == Below || (folded && m_unfold->isChecked());

    QRect list = rect(), panel;
    if (folded)
    {
        const int h = m_unfold->sizeHint().height();
        m_unfold->setGeometry(QStyle::visualRect(layoutDirection(), rect(),
            QRect(0, height() - h, std::min(width(), m_unfold->sizeHint().width()), h)));
        list.setHeight(height() - h - gap / 2);
    }
    if (m_placement == Right)
    {
        panel = QRect(width() - panelWidth, 0, panelWidth, height());
        list.setWidth(width() - panelWidth - gap);
    }
    else if (open)
    {
        const int h = list.height() * (folded ? 3 : 2) / 5;
        panel = QRect(0, list.height() - h, width(), h);
        list.setHeight(list.height() - h - gap);
    }
    if (m_panel)
        m_panel->setBeside(m_placement != Right);
    m_settings->setGeometry(QStyle::visualRect(layoutDirection(), rect(), list));
    if (open)
        m_panelArea->setGeometry(QStyle::visualRect(layoutDirection(), rect(), panel));
    m_panelArea->setVisible(open);
    m_unfold->setVisible(folded);
}

}
