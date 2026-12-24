#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Qt JS fixture for the actual Home folder callbacks; never accesses a network."""
import json
import re
import sys
import tempfile
from pathlib import Path

from PySide6.QtCore import QCoreApplication, QDir, QUrl
from PySide6.QtQml import QJSEngine

repo = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
home = (repo / "modules/gui/qt/medialibrary/qml/HomePage.qml").read_text()
main = (repo / "modules/gui/qt/maininterface/qml/MainInterface.qml").read_text()
chip = home[home.index("id: chip\n"):home.index("id: chipRow")]
props = re.findall(r"readonly property string (_\w+): (.*?)(?=\n\s*(?:readonly property|height:))", chip, re.S)
open_handler = re.search(r"TapHandler \{\s*onTapped: (.*?)\n\s*\}", chip, re.S).group(1)
menu_handler = re.search(r"acceptedButtons: Qt.RightButton\s*onTapped: \{(.*?)\n\s*\}\n\s*\}", chip, re.S).group(1)
add = re.search(r"function addFolder\(url\) \{(.*?)\n\s*\}", home, re.S).group(0)
looked_up = re.search(r"function onFolderLookedUp\(.*?\) \{.*?\n\s*\}", main, re.S).group(0)

app = QCoreApplication([])
engine = QJSEngine()
flags = QUrl.ComponentFormattingOption(
    (QUrl.RemovePassword | QUrl.PreferLocalFile | QUrl.NormalizePathSegments).value
)

def run(source):
    result = engine.evaluate("(function() {\n" + source + "\n})()")
    if result.isError():
        raise AssertionError(result.toString())
    return result.toVariant()

failures = []
with tempfile.TemporaryDirectory() as directory:
    local = Path(directory) / "A # %2F  Café"
    local.mkdir()
    for folder in (
        QUrl.fromLocalFile(str(local)),
        QUrl("file://fileserver/Share/A%252F%23"),
        QUrl("smb://fileserver/Share/A%2FB%23"),
    ):
        # Mirror MLFoldersBaseModel::data(MRL/DisplayUrl). Both are strings;
        # the network-shaped URL cases are pure Qt values, not network IO.
        mrl = folder.toString(QUrl.FullyEncoded)
        display = folder.toDisplayString(flags)
        if folder.isLocalFile():
            display = QDir.toNativeSeparators(display)
        variables = "\n".join("const " + name + " = " + expression + ";" for name, expression in props)
        chip_values = ",".join(name for name, _ in props)
        script = """
const calls = [];
const url = %s, display_url = %s;
%s
const chip = {url, index: 0, %s};
let action = 0;
const MainCtx = {mediaLibrary: {lookUpFolder(...args) {calls.push(args);}}};
const MediaLib = MainCtx.mediaLibrary;
const MediaFolders = {folderMenu(value) {
    calls.push(["menu", value]);
    // The model can reset while its native menu is open.
    chip.url = "file:///changed-row";
    return action;
}};
const mlFolders = {
    remove(value) {calls.push(["remove", value]);},
    removeAt(index) {calls.push(["removeRow", index]);}
};
function open() { %s }
function menu() { %s }
%s
open();
menu();
chip.url = url;
action = 1;
menu();
addFolder(url);
return calls;
""" % (json.dumps(mrl), json.dumps(display), variables, chip_values, open_handler, menu_handler, add)
        actual = run(script)
        if actual != [
            [mrl, False], ["menu", mrl], [mrl, False],
            ["menu", mrl], ["remove", mrl], [mrl, True],
        ]:
            failures.append(f"{mrl}: {actual!r}")

actual = run("""
const calls = [];
const History = {push(...args) { calls.push(["open", ...args]); }};
const dropFolders = {item: {add(url) {calls.push(["add", url]);}}};
%s
onFolderLookedUp("old", false, null, "", false);
onFolderLookedUp("new", false, null, "", true);
onFolderLookedUp("existing", true, 7, "Folder", false);
onFolderLookedUp("chosen-existing", true, 8, "Other", true);
return calls;
""" % looked_up)
if actual != [
    ["add", "new"],
    ["open", ["video", "all", "folder"], {"parentId": 7, "title": "Folder"}],
    ["open", ["video", "all", "folder"], {"parentId": 8, "title": "Other"}],
]:
    failures.append(f"lookup routing: {actual!r}")
assert not failures, "\n".join(failures)
print("Folder tiles preserve stored MRLs; only explicit Add adds on miss")
