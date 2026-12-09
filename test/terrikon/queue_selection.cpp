#include "../../modules/gui/qt/terrikon/queue_selection.hpp"

#include <cassert>
#include <vector>

int main()
{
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
}
