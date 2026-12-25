/*****************************************************************************
 * queue_selection.hpp: resolve the exact selected queue entry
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

#ifndef TERRIKON_QUEUE_SELECTION_HPP
#define TERRIKON_QUEUE_SELECTION_HPP

#include <limits>
#include <cstdint>
#include <optional>

namespace terrikon {

// The click, not completion of a lookup, decides which selection wins.
// Only the GUI thread issues or checks these tokens.
class PlaylistPlayIntent
{
public:
    struct Token {
        std::uint64_t generation;
        std::uint64_t queueEdits;
        bool replacesQueue;
        std::uint64_t queueGeneration;
        std::uint64_t externalGeneration = 0;
    };
    Token begin(bool replacesQueue = false, std::uint64_t externalGeneration = 0)
    {
        return {++m_generation, m_queueEdits, replacesQueue, m_queueGeneration, externalGeneration};
    }
    // A transport action or another playback selection cancels autoplay,
    // not an ordinary append. Clearing or replacing the queue cancels both.
    bool acceptsAppend(Token token) const
    {
        return token.generation != 0 && token.queueGeneration == m_queueGeneration;
    }
    bool accepts(Token token, std::uint64_t externalGeneration = 0) const
    {
        return acceptsAppend(token) && token.generation == m_generation
            && token.externalGeneration == externalGeneration
            && (!token.replacesQueue || token.queueEdits == m_queueEdits);
    }
    void queueEdited() { ++m_queueEdits; }
    void queueCleared()
    {
        queueEdited();
        ++m_queueGeneration;
        begin();
    }
    std::uint64_t queueGeneration() const { return m_queueGeneration; }

private:
    std::uint64_t m_generation = 0;
    std::uint64_t m_queueEdits = 0;
    std::uint64_t m_queueGeneration = 0;
};


// Append in list order, but only return a playable start if the selected row
// itself contributed an entry. An empty group must never fall through to a
// different track. Callers keep staged output private until this succeeds.
template<class Output, class Append>
std::optional<int> appendSelectedQueue(int count, int selected, Output &out, Append append)
{
    if (selected < 0 || selected >= count)
        return std::nullopt;

    std::optional<int> start;
    for (int i = 0; i < count; ++i)
    {
        const auto before = out.size();
        append(i, out);
        if (i == selected)
        {
            if (out.size() == before || before > std::numeric_limits<int>::max())
                return std::nullopt;
            start = static_cast<int>(before);
        }
    }
    return start;
}

// Rows in the view can outlive a change to the underlying query. Match the
// displayed identity at the same position; searching elsewhere would pick
// a different occurrence when the playlist contains duplicate media.
template<class Id, class Output, class IdAt, class ToValue>
std::optional<int> appendSelectedQueueIds(int count, int selected, const Id &expected,
                                          Output &out, IdAt idAt, ToValue toValue)
{
    if (selected < 0 || selected >= count || idAt(selected) != expected)
        return std::nullopt;

    return appendSelectedQueue(count, selected, out, [&](int i, Output &target) {
        if (auto id = idAt(i))
            target.push_back(toValue(*id));
    });
}

}
#endif
