#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Deliver the actual Qt Browse callback after navigating to another view."""

import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[2]
source = (repo / "modules/gui/qt/network/networkmediamodel.cpp").read_text()
start = source.index("void NetworkMediaModelPrivate::ListenerCb::onItemRemoved(")
end = source.index("\n}", start) + 2
harness = r'''
#include <cassert>
#include <cstdint>
#include <functional>
#include <vector>
#include <utility>
#include <cstdio>

using MediaTreePtr = int;
using SharedInputItem = int;
using quint64 = uint64_t;
struct input_item_node_t { int p_item; };
enum class ConnectionType { Queued };
namespace Qt { constexpr auto QueuedConnection = ConnectionType::Queued; }
static std::vector<std::function<void()>> jobs;
struct QMetaObject {
    template<class Model, class Fn>
    static void invokeMethod(Model *, Fn fn, ConnectionType) { jobs.push_back(std::move(fn)); }
};
struct NetworkMediaModel;
struct NetworkMediaModelPrivate {
    struct ListenerCb {
        NetworkMediaModel *model;
        quint64 generation;
        void onItemRemoved(MediaTreePtr, input_item_node_t *, input_item_node_t *const *, size_t);
    };
    struct { MediaTreePtr tree; SharedInputItem media; } m_treeItem{5, 9};
    quint64 m_browseGeneration = 3;
    int removals = 0;
    bool isCurrentBrowse(quint64 generation, MediaTreePtr tree, SharedInputItem media) const
    { return generation == m_browseGeneration && tree == m_treeItem.tree && media == m_treeItem.media; }
    void removeItem(const SharedInputItem &parent, const std::vector<SharedInputItem> &items)
    { if (parent == m_treeItem.media) removals += (int)items.size(); }
};
struct NetworkMediaModel {
    NetworkMediaModelPrivate d;
    NetworkMediaModelPrivate *d_func() { return &d; }
};
'''
main = r'''
int main()
{
    NetworkMediaModel model;
    NetworkMediaModelPrivate::ListenerCb first{&model, 1};
    NetworkMediaModelPrivate::ListenerCb latest{&model, 3};
    input_item_node_t parent{9}, child{12};
    input_item_node_t *children[]{&child};
    first.onItemRemoved(5, &parent, children, 1); // Old view of the same node.
    latest.onItemRemoved(4, &parent, children, 1); // Different source tree.
    latest.onItemRemoved(5, &parent, children, 1); // Real removal of current item.
    for (const auto &job : jobs) job();
    if (model.d.removals != 1)
    {
        fprintf(stderr, "Only one current Browse removal expected (got %d)\n", model.d.removals);
        return 1;
    }
}
'''

with TemporaryDirectory() as scratch:
    program = Path(scratch) / "browse.cpp"
    binary = Path(scratch) / "browse"
    program.write_text(harness + source[start:end] + main)
    subprocess.run([os.getenv("CXX", "c++"), "-std=c++20", str(program), "-o", str(binary)],
                   check=True)
    subprocess.run([str(binary)], check=True)
