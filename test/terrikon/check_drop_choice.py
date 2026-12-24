#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the real drop callbacks with a local, deterministic chooser."""
import os
from pathlib import Path
import subprocess

repo = Path(__file__).resolve().parents[2]
source = (repo / "modules/gui/qt/maininterface/qml/MainInterface.qml").read_text()
start=source.index('                function onDropClassified(request, urls, folders) {')
end=source.index('\n                }',start)+len('\n                }')
test = r'''
const assert = require("node:assert/strict");
const calls = [];
let choose = true;
let available = true;
let action = 1;
let duringDialog = () => {};
let current = 1;
const dropFolders = { get item() { return available ? {} : null; } };
const dropArea = { get chooseFolderAction() { return choose && available; } };
const MainCtx = { get mediaLibrary() { return available ? {
    lookUpFolder(url, addIfMissing) { calls.push(["folder", url, addIfMissing]); }
} : null; } };
const MainPlaylistController = { append(urls) { calls.push(["play", ...urls]); } };
const MediaFolders = { finishDrop(request, urls, skippedFolders) { if (urls.length) calls.push(["play", ...urls]); if (skippedFolders) calls.push(["skipped"]); }, isCurrentDrop(request) { return request === current; }, askDropAction() { calls.push(["ask"]); duringDialog(); return action; } };
const later = [];
const Qt = { callLater(f) { later.push(f); } };
const urls = ["file:///folder", "file:///ordinary.mp4"];
const folders = ["file:///folder"];
function run() { while (later.length) later.shift()(); }
onDropClassified(current, urls, folders);
duringDialog = () => { choose = false };
run();
assert.deepEqual(calls.splice(0), [["ask"],["folder",folders[0],true],["play",urls[1]]]);

// The preference now controls the next drop, not the explicit prior choice.
onDropClassified(current, urls, folders);
run();
assert.deepEqual(calls.splice(0), [["play",...urls]]);
choose = true;
duringDialog = () => { available = false; };
onDropClassified(current, urls, folders);
run();
assert.deepEqual(calls.splice(0), [["ask"],["play",urls[1]],["skipped"]]);
available = true;
duringDialog = () => {};
action = -1;
onDropClassified(current, urls, folders);
run();
assert.deepEqual(calls.splice(0), [["ask"]]);
// A newer explicit drop supersedes a scheduled, or still-open, older choice.
action = 1;
onDropClassified(current, urls, folders);
++current;
run();
assert.deepEqual(calls.splice(0), [["play",urls[1]],["skipped"]]);
onDropClassified(current, urls, folders);
duringDialog = () => { ++current; action = -2; };
run();
assert.deepEqual(calls.splice(0), [["ask"],["play",urls[1]],["skipped"]]);
// A superseded folder-only choice does not silently vanish or get auto-added.
onDropClassified(current, folders, folders);
++current;
run();
assert.deepEqual(calls.splice(0), [["skipped"]]);
// Superseded folder with chooser now disabled goes to VLC, not the library.
choose = false;
onDropClassified(current - 1, urls, folders);
assert.deepEqual(calls.splice(0), [["play",...urls]]);
console.log("An open chooser honors the decision; the next drop uses the new setting");
'''
subprocess.run([os.getenv('NODE', 'node')], input=source[start:end] + test,
               text=True, check=True)
