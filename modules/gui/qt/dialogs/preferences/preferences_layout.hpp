// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef VLC_QT_PREFERENCES_LAYOUT_HPP
#define VLC_QT_PREFERENCES_LAYOUT_HPP

#include <QBoxLayout>
#include <QCheckBox>
#include <QLabel>
#include <QListView>
#include <QScrollArea>
#include <QScrollBar>
#include <QLayout>
#include <QStyleOptionButton>
#include <QStylePainter>
#include <QTextLayout>

#include <algorithm>

namespace prefs
{

// Put the same controls on another line when their natural sizes no longer
// fit. Unlike a shrink-only policy, this gives translated buttons room.
class FlowLayout : public QLayout
{
public:
    explicit FlowLayout(QWidget *parent = nullptr) : QLayout(parent)
    {
        setContentsMargins(0, 0, 0, 0);
        setSpacing(6);
    }
    ~FlowLayout() override
    {
        while (auto *item = takeAt(0))
            delete item;
    }

    void addItem(QLayoutItem *item) override { m_items.append(item); invalidate(); }
    int count() const override { return m_items.size(); }
    QLayoutItem *itemAt(int index) const override { return m_items.value(index); }
    QLayoutItem *takeAt(int index) override
    {
        if (index < 0 || index >= count())
            return nullptr;
        auto *item = m_items.takeAt(index);
        invalidate();
        return item;
    }
    void alignLastToEnd() { m_alignLast = true; invalidate(); }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override
    {
        return arrange(QRect(0, 0, width, 0), false);
    }
    QSize minimumSize() const override
    {
        QSize size(0, 0);
        for (auto *item : m_items)
            if (!item->isEmpty())
                size = size.expandedTo(item->minimumSize());
        return size.grownBy(contentsMargins());
    }
    QSize sizeHint() const override
    {
        QSize size(0, 0);
        for (auto *item : m_items)
            if (!item->isEmpty())
                size = QSize(size.width() + (size.width() ? spacing() : 0) + item->sizeHint().width(),
                             std::max(size.height(), item->sizeHint().height()));
        return size.grownBy(contentsMargins());
    }
    void setGeometry(const QRect &rect) override
    {
        QLayout::setGeometry(rect);
        arrange(rect, true);
    }

private:
    int arrange(const QRect &rect, bool apply) const
    {
        const auto area = rect.marginsRemoved(contentsMargins());
        const auto direction = parentWidget() ? parentWidget()->layoutDirection() : Qt::LeftToRight;
        int x = area.x(), y = area.y(), rowHeight = 0;
        for (auto *item : m_items)
        {
            if (item->isEmpty())
                continue;
            const int width = std::clamp(item->sizeHint().width(), item->minimumSize().width(),
                std::max(item->minimumSize().width(), area.width()));
            if (x != area.x() && x + width > area.x() + area.width())
            {
                x = area.x();
                y += rowHeight + spacing();
                rowHeight = 0;
            }
            const int height = item->hasHeightForWidth()
                ? item->heightForWidth(width) : item->sizeHint().height();
            if (apply)
            {
                const int start = m_alignLast && item == m_items.constLast()
                    ? std::max(x, area.x() + area.width() - width) : x;
                item->setGeometry(QStyle::visualRect(direction, area, QRect(start, y, width, height)));
            }
            x += width + spacing();
            rowHeight = std::max(rowHeight, height);
        }
        return y + rowHeight - rect.y() + contentsMargins().bottom();
    }

    QList<QLayoutItem *> m_items;
    bool m_alignLast = false;
};

inline void layoutSimplePanels(QVBoxLayout &layout, QWidget &categories, QWidget &pages)
{
    layout.addWidget(&categories);
    // Only the page should grow vertically. The category flow still takes
    // enough height for however many rows fit at the current width.
    layout.addWidget(&pages, 1);
}

inline void layoutFooter(QWidget &footer, QWidget &types, QWidget &actions)
{
    auto *layout = new FlowLayout(&footer);
    layout->addWidget(&types);
    layout->addWidget(&actions);
    layout->alignLastToEnd();
}

inline void wrapRow(QBoxLayout *row)
{
    auto *container = row->parentWidget();
    auto *flow = new FlowLayout;
    flow->setContentsMargins(row->contentsMargins());
    if (row->spacing() >= 0)
        flow->setSpacing(row->spacing());
    while (auto *item = row->takeAt(0))
        flow->addItem(item);
    delete row;
    container->setLayout(flow);
}

template <typename Ui>
void reflowInterface(Ui &ui, QWidget &panel)
{
    wrapRow(ui.LooknfeelSelection_l);
    wrapRow(ui.playerStyleButtons);
    for (auto *label : panel.findChildren<QLabel *>())
        label->setWordWrap(true);
}

inline void fitStyleCards(QListView &list)
{
    // QListView already wraps icon cells and keeps its vertical scroll.
    const int scrollbar = list.style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, &list);
    list.setMinimumWidth(list.gridSize().width() + 2 * list.frameWidth() + scrollbar + 8);
}

inline void addCompatibilityRow(QVBoxLayout &layout, QLabel &description, QWidget &choice)
{
    description.setWordWrap(true);
    description.setAlignment(Qt::AlignLeading | Qt::AlignTop);
    description.setBuddy(&choice);

    // Keep the switch at its natural width and give the description the
    // rest. QFormLayout can give each label a different, much narrower
    // width based on its text, even when there is room.
    auto *row = new QHBoxLayout;
    row->addWidget(&description, 1);
    row->addWidget(&choice, 0, Qt::AlignTop);
    layout.addLayout(row);
}

inline void revealGroup(QScrollArea &area, const QWidget &group)
{
    const int top = group.mapTo(area.widget(), QPoint()).y();
    area.horizontalScrollBar()->setValue(0);
    area.verticalScrollBar()->setValue(top);
}


}

// Keep QCheckBox's keyboard, accessible name and native indicator. Only the
// displayed label gets line breaks; the actual option text is unchanged.
class PrefsWrapCheckBox : public QCheckBox
{
public:
    explicit PrefsWrapCheckBox(QWidget *parent = nullptr) : QCheckBox(parent)
    {
        auto policy = sizePolicy();
        policy.setHorizontalPolicy(QSizePolicy::Preferred);
        policy.setVerticalPolicy(QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }

    PrefsWrapCheckBox(const QString &text, QWidget *parent = nullptr) : PrefsWrapCheckBox(parent)
    {
        setText(text);
    }

    QSize minimumSizeHint() const override
    {
        return {std::min(sizeHint().width(),
                         textInset() + fontMetrics().horizontalAdvance(QLatin1Char('M')) * 8),
                sizeHint().height()};
    }

    int heightForWidth(int width) const override
    {
        const auto s = wrappedText(width);
        return sizeHint().height() + s.count(QLatin1Char('\n')) * fontMetrics().lineSpacing();
    }

protected:
    bool hitButton(const QPoint &pos) const override { return rect().contains(pos); }

    void paintEvent(QPaintEvent *) override
    {
        QStyleOptionButton option;
        initStyleOption(&option);
        option.text = wrappedText(width());
        QStylePainter painter(this);
        painter.drawControl(QStyle::CE_CheckBox, option);
    }

private:
    int textInset() const
    {
        QStyleOptionButton option;
        initStyleOption(&option);
        return style()->sizeFromContents(QStyle::CT_CheckBox, &option,
                                        QSize(0, fontMetrics().height()), this).width();
    }

    QString wrappedText(int width) const
    {
        const QString label = text();
        if (width >= sizeHint().width())
            return label;

        QTextLayout lines(label, font());
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        lines.setTextOption(option);
        const int available = std::max(1, width - textInset());
        QString display;
        lines.beginLayout();
        for (auto line = lines.createLine(); line.isValid(); line = lines.createLine())
        {
            line.setLineWidth(available);
            if (line.textStart() != 0)
                display += QLatin1Char('\n');
            display += label.mid(line.textStart(), line.textLength()).trimmed();
        }
        lines.endLayout();
        return display;
    }
};

#endif
