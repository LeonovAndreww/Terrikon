#include "../../modules/gui/qt/terrikon/queue_selection.hpp"

#include <cassert>
#include <vector>

int main()
{
    terrikon::PlaylistPlayIntent intent;
    const auto slowFolder = intent.begin();
    const auto quickTrack = intent.begin();
    assert(intent.accepts(quickTrack));
    assert(!intent.accepts(slowFolder));
    assert(intent.acceptsAppend(slowFolder));
    intent.queueCleared();
    assert(!intent.acceptsAppend(slowFolder));
    assert(!intent.acceptsAppend(quickTrack));
    terrikon::PlaylistPlayIntent otherLibrary;
    assert(!otherLibrary.accepts(quickTrack));

    using Groups = std::vector<std::vector<int>>;
    const auto resolve = [](const Groups &groups, int selected, std::vector<int> &out) {
        return terrikon::appendSelectedQueue(static_cast<int>(groups.size()), selected, out,
            [&groups](int i, auto &target) {
                target.insert(target.end(), groups[i].begin(), groups[i].end());
            });
    };

    // Missing model rows before the selection do not move playback off it.
    std::vector<int> ids;
    assert(resolve({{10}, {}, {30}, {40}}, 2, ids) == 1);
    assert((ids == std::vector<int>{10, 30, 40}));

    // Resolve media separately: a vanished selected ID must not select its neighbor.
    std::vector<int> media;
    assert(!resolve({{10}, {}, {40}}, 1, media));
    media.clear();
    assert(!resolve({{10}, {20}, {}}, 2, media));
    media.clear();
    assert(!resolve({{}, {20}}, 0, media));
    media.clear();
    assert(!resolve({{10}}, 1, media) && media.empty());

    // A selected group that contributes several entries starts at its first one.
    assert(resolve({{1, 2}, {}, {3, 4}, {5}}, 2, media) == 2);
    assert((media == std::vector<int>{1, 2, 3, 4, 5}));

    using Rows = std::vector<std::optional<int>>;
    const auto resolveIds = [](const Rows &rows, int selected, int expected, std::vector<int> &out) {
        return terrikon::appendSelectedQueueIds(static_cast<int>(rows.size()), selected, expected, out,
            [&rows](int i) { return rows[i]; }, [](int id) { return id; });
    };
    std::vector<int> staged;

    // Removing a middle relation shifts a different song into the old row.
    assert(!resolveIds({10, 30, 40}, 1, 20, staged) && staged.empty());
    assert(!resolveIds({10, std::nullopt, 40}, 1, 20, staged) && staged.empty());
    assert(!resolveIds({10, 20}, 2, 30, staged) && staged.empty());

    // Do not search for a matching duplicate at a different position.
    assert(!resolveIds({20, 30, 40}, 1, 20, staged) && staged.empty());

    // Preserve the second occurrence and skip unavailable neighboring rows.
    assert(resolveIds({20, std::nullopt, 20, 40}, 2, 20, staged) == 1);
    assert((staged == std::vector<int>{20, 20, 40}));
}
