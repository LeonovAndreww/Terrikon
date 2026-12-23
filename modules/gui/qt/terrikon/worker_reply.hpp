/*****************************************************************************
 * worker_reply.hpp: return worker results only to living Qt objects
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

#ifndef TERRIKON_WORKER_REPLY_HPP
#define TERRIKON_WORKER_REPLY_HPP

#include <QObject>
#include <memory>
#include <mutex>
#include <utility>

namespace terrikon {

/* Construct on the owning Qt thread. Workers keep the inbox, not a raw
 * application pointer: destroying the receiver or its parent closes it
 * under the same lock used to post a completion. */
class WorkerReply final : public QObject
{
public:
    class Inbox
    {
    public:
        bool isOpen()
        {
            std::lock_guard<std::mutex> lock(m_lock);
            return m_receiver != nullptr;
        }

        template<class Result, class Done>
        void post(Result result, Done done)
        {
            std::lock_guard<std::mutex> lock(m_lock);
            if (!m_receiver)
                return;
            QObject *receiver = m_receiver;
            QMetaObject::invokeMethod(receiver, [receiver, result = std::move(result), done = std::move(done)] {
                receiver->deleteLater();
                done(result);
            }, Qt::QueuedConnection);
        }

    private:
        friend class WorkerReply;
        std::mutex m_lock;
        QObject *m_receiver = nullptr;
    };

    explicit WorkerReply(QObject *context)
        : QObject(context), m_inbox(std::make_shared<Inbox>())
    {
        m_inbox->m_receiver = this;
    }

    ~WorkerReply() override
    {
        std::lock_guard<std::mutex> lock(m_inbox->m_lock);
        m_inbox->m_receiver = nullptr;
    }

    std::shared_ptr<Inbox> inbox() const { return m_inbox; }

private:
    std::shared_ptr<Inbox> m_inbox;
};

}
#endif
