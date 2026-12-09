#include "../../../modules/gui/qt/terrikon/clip_publish.hpp"

#include <cassert>
#include <fstream>
#include <iterator>
#include <string>

int main(int argc, char **argv)
{
    assert(argc == 2);
    namespace fs = std::filesystem;
    using terrikon::ClipPublish;
    const fs::path directory = argv[1];
    const auto stage = directory / "staging";
    assert(fs::create_directory(stage));
    const auto part = stage / "clip";
    const auto requested = directory / "requested";
    const auto sibling = directory / "sibling";
    std::ofstream(part) << "finished video";
    // A different program creates this after encoding has begun.
    std::ofstream(requested) << "existing video";
    assert(terrikon::publishNewClip(part, requested) == ClipPublish::Occupied);
    const auto content = [](const fs::path &p) {
        std::ifstream in(p);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    assert(content(requested) == "existing video");
    assert(content(part) == "finished video");
    assert(terrikon::publishNewClip(part, sibling) == ClipPublish::Published);
    fs::remove_all(stage);
    assert(content(sibling) == "finished video");
    assert(terrikon::publishNewClip(part, directory / "not-created") == ClipPublish::Failed);
}
