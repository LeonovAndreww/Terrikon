/*****************************************************************************
 * cover_palette.hpp: bounded background cover decoding
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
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

#ifndef TERRIKON_COVER_PALETTE_HPP
#define TERRIKON_COVER_PALETTE_HPP

#include "worker_reply.hpp"

#include <QColor>
#include <QImageReader>
#include <QList>
#include <QPointer>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace terrikon {

struct CoverPalette
{
    QColor color;
    QList<QColor> shades;
};

inline CoverPalette decodeCoverPalette(const QString &path)
{
    QColor found;
    QList<QColor> colors;
    QImageReader reader(path);
    reader.setScaledSize(QSize(24, 24));
    const QImage image = reader.read();
    if (!image.isNull())
    {
        const QImage small = image.scaled(24, 24, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                  .convertToFormat(QImage::Format_RGB32);
        double r = 0., g = 0., b = 0., total = 0.;
        for (int y = 0; y < small.height(); ++y)
            for (int x = 0; x < small.width(); ++x)
            {
                const QColor pixel = QColor::fromRgb(small.pixel(x, y));
                const double weight = .02 + pixel.hsvSaturationF() * pixel.hsvSaturationF()
                                            * std::min(1., pixel.valueF() * 1.6);
                r += pixel.redF() * weight;
                g += pixel.greenF() * weight;
                b += pixel.blueF() * weight;
                total += weight;
            }
        /* The main colours: the hues that weigh most, apart from each
         * other, for the gradient */
        struct Bucket { double r = 0., g = 0., b = 0., weight = 0.; } buckets[24];
        for (int y = 0; y < small.height(); ++y)
            for (int x = 0; x < small.width(); ++x)
            {
                const QColor pixel = QColor::fromRgb(small.pixel(x, y));
                const float sat = pixel.hsvSaturationF(), val = pixel.valueF();
                if (sat < .18f || val < .18f)
                    continue;
                const double weight = sat * sat * std::min(1., val * 1.6);
                Bucket &bucket = buckets[int(std::max(0.f, pixel.hsvHueF()) * 24) % 24];
                bucket.r += pixel.redF() * weight;
                bucket.g += pixel.greenF() * weight;
                bucket.b += pixel.blueF() * weight;
                bucket.weight += weight;
            }
        QList<int> chosen;
        for (int pick = 0; pick < 3; ++pick)
        {
            int best = -1;
            for (int i = 0; i < 24; ++i)
            {
                bool adjacent = false;
                for (int other : chosen)
                    adjacent = adjacent || (i - other + 24) % 24 <= 1 || (other - i + 24) % 24 <= 1;
                if (!adjacent && buckets[i].weight > 0.
                    && (best < 0 || buckets[i].weight > buckets[best].weight))
                    best = i;
            }
            if (best < 0 || (!chosen.isEmpty() && buckets[best].weight < buckets[chosen.first()].weight * .12))
                break;
            chosen << best;
        }
        for (int i : chosen)
        {
            const Bucket &bucket = buckets[i];
            QColor color = QColor::fromRgbF(float(bucket.r / bucket.weight), float(bucket.g / bucket.weight),
                                            float(bucket.b / bucket.weight));
            float hue, saturation, value;
            color.getHsvF(&hue, &saturation, &value);
            colors << QColor::fromHsvF(hue, saturation, std::max(value, .85f));
        }
        if (total > 0.)
        {
            found = QColor::fromRgbF(float(r / total), float(g / total), float(b / total));
            /* Light enough to show on the dark player */
            float hue, saturation, value;
            found.getHsvF(&hue, &saturation, &value);
            found = QColor::fromHsvF(hue, saturation, std::max(value, .85f));
        }
    }
    /* One colour only (a grey cover with a touch of it): it and a paler one */
    if (colors.size() == 1)
    {
        float hue, saturation, value;
        colors.first().getHsvF(&hue, &saturation, &value);
        colors << QColor::fromHsvF(std::fmod(hue + .08f, 1.f), saturation * .55f, 1.f);
    }
    return {std::move(found), std::move(colors)};
}

// One read in flight and only the most recent pending read, even when the
// interface is reopened. A blocked filesystem read does not hold up Qt.
class CoverPaletteLoader final : public QObject
{
public:
    using Read = std::function<CoverPalette(const QString &)>;
    using Done = std::function<void(CoverPalette)>;

    explicit CoverPaletteLoader(QObject *parent = nullptr, Read read = decodeCoverPalette)
        : QObject(parent), m_read(std::move(read))
    {}

    ~CoverPaletteLoader() override
    {
        if (m_ticket)
            m_ticket->store(false);
    }

    void request(QString path, Done done)
    {
        if (m_ticket)
            m_ticket->store(false);
        if (m_reply)
            m_reply->deleteLater();
        if (path.isEmpty())
            return;

        auto ticket = m_ticket = std::make_shared<std::atomic_bool>(true);
        auto *reply = new WorkerReply(this);
        m_reply = reply;
        const auto inbox = reply->inbox();
        enqueue([path = std::move(path), read = m_read, inbox, ticket, done = std::move(done)] {
            if (!ticket->load())
                return;
            inbox->post(read(path), [ticket, done](const CoverPalette &palette) {
                if (ticket->load())
                    done(palette);
            });
        });
    }

private:
    struct State {
        std::mutex lock;
        std::function<void()> pending;
        bool running = false;
    };

    static void enqueue(std::function<void()> job)
    {
        static const auto shared = std::make_shared<State>();
        const auto state = shared;
        std::lock_guard<std::mutex> lock(state->lock);
        state->pending = std::move(job);
        if (state->running)
            return;
        state->running = true;
        try
        {
            std::thread([state] {
                for (;;)
                {
                    std::function<void()> next;
                    {
                        std::lock_guard<std::mutex> lock(state->lock);
                        if (!state->pending)
                        {
                            state->running = false;
                            return;
                        }
                        next.swap(state->pending);
                    }
                    next();
                }
            }).detach();
        }
        catch (const std::system_error &)
        {
            state->running = false;
            state->pending = {};
        }
    }

    const Read m_read;
    std::shared_ptr<std::atomic_bool> m_ticket;
    QPointer<WorkerReply> m_reply;
};

}
#endif
