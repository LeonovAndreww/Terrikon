#!/usr/bin/env python3
"""Every text of the interface must reach the translators, and Russian must have it."""

import re
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
qt = root / "modules/gui/qt"

# Names of modules, seen in the list of all options only
NAMES = {"QtWayland", " calls for compositing with Qt", "QtX11", "Qt extra X11 features"}
KEYWORDS = {"_", "N_", "Q_", "qtr", "qsTr", "vlc_ngettext"}
TOKEN = re.compile(r'''//[^\n]*|\\\r?\n|/\*.*?\*/|(?:u8|[uUL])?R"(?P<mark>[^()\\\s]*)\((?P<raw>.*?)\)(?P=mark)"'''
                   r'''|"(?P<text>(?:\\.|[^"\\\n])*)"|'(?P<single>(?:\\.|[^'\\\n])*)'|\w+|\S''', re.S)
ESCAPES = {"n": "\n", "t": "\t", "r": "\r", "a": "\a", "b": "\b", "f": "\f", "v": "\v"}


def unescape(text):
    """The text of a C, JavaScript or po string literal."""
    def one(match):
        code = match[1]
        if code[0] == "x" and len(code) > 1:
            return chr(int(code[1:], 16)).encode("latin-1")
        if code[0] in "uU" and len(code) > 1:
            return chr(int(code[1:], 16)).encode()
        return ESCAPES.get(code, code).encode()
    parts = re.split(r"(\\(?:x[0-9a-fA-F]{2}|u[0-9a-fA-F]{4}|U[0-9a-fA-F]{8}|\n|.))", text, flags=re.S)
    return b"".join(one(re.match(r"\\(.+)", part, re.S)) if part.startswith("\\") else part.encode()
                    for part in parts).decode()


def literal(token, script):
    if token["text"] is not None:
        return unescape(token["text"])
    if token["raw"] is not None:
        return token["raw"]
    if script and token["single"] is not None:
        return unescape(token["single"])
    return None


def texts(source, script=False):
    """(line, text) of every literal in the first argument of a translation call,
    also when there are two to choose from: qtr(on ? "a" : "b")."""
    tokens = [token for token in TOKEN.finditer(source) if not token[0].startswith(("//", "/*", "\\"))]
    for i, token in enumerate(tokens):
        if token[0] not in KEYWORDS or i + 1 == len(tokens) or tokens[i + 1][0] != "(":
            continue
        depth, text, line = 1, None, 0
        for token in tokens[i + 2:]:
            part = literal(token, script)
            if part is not None and depth == 1:
                line = line or source.count("\n", 0, token.start()) + 1
                text = (text or "") + part
                continue
            if text is not None:
                yield line, text
                text, line = None, 0
            depth += (token[0] in "([{") - (token[0] in ")]}")
            if depth == 0 or (depth == 1 and token[0] == ","):
                break


def catalog(source):
    """The msgids with a finished translation."""
    done = set()
    for block in re.split(r"\n\s*\n", source):
        lines = [line for line in block.splitlines() if not line.startswith("#~")]
        if any(line.startswith("#,") and "fuzzy" in line for line in lines):
            continue
        fields = {}
        for line in lines:
            match = re.fullmatch(r'(?:(msg\w+(?:\[\d\])?)\s+)?"(.*)"', line.strip())
            if match:
                name = match[1] or name
                fields[name] = fields.get(name, "") + unescape(match[2])
        translations = [value for key, value in fields.items() if key.startswith("msgstr")]
        if translations and all(translations):
            done.add(fields["msgid"])
    return done


# The search itself
sample = 'f(qtr("a\\"b" /* c */\\\n  "d"), N_(R"(e)"), qtr(x ? "f" : g("no")), _(y)); // qtr("no")\nqsTr("h", "no")'
assert list(texts(sample)) == [(1, 'a"bd'), (2, "e"), (2, "f"), (3, "h")], list(texts(sample))
assert catalog('msgid "a"\nmsgstr ""\n"b"\n\n#, fuzzy\nmsgid "c"\nmsgstr "d"\n\nmsgid "e"\nmsgstr ""\n\n#~ msgid "f"\n#~ msgstr "g"') == {"a"}

subprocess.run([sys.executable, qt / "scripts/gen_marked_strings.py", "--check"], check=True)
listed = {line for line in (root / "po/POTFILES.in").read_text().splitlines() if not line.startswith("#")}
russian = catalog((root / "po/ru.po").read_text(encoding="utf-8"))
problems, count = [], 0
for path in sorted(qt.rglob("*")):
    if path.suffix not in (".c", ".cpp", ".h", ".hpp", ".qml"):
        continue
    name = path.relative_to(root).as_posix()
    for line, text in texts(path.read_text(encoding="utf-8"), path.suffix == ".qml"):
        count += 1
        if not text or text in NAMES:
            continue
        if text not in russian:
            problems.append(f"{name}:{line}: no Russian text for {text!r}")
        if name not in listed:
            problems.append(f"{name}:{line}: the file is not in po/POTFILES.in")
assert count > 1000, f"only {count} texts found"
if problems:
    sys.exit("\n".join(problems))

# The reason of a failed clip is shown as it is
clips = (qt / "terrikon/media_tools.cpp").read_text(encoding="utf-8")
plain = re.findall(r'(?:\berror = |finish\(false, |finished\(false, {}, |[?:] |return )QStringLiteral\(("[A-Z][^"]* [^"]*\.")\)', clips)
assert not plain, f"media_tools.cpp: errors without translation: {plain}"

# Setup: messages come from the language files, and Russian has all of them
nsis = root / "extras/package/win32/NSIS"
for path in (nsis / "vlc.win32.nsi.in", *nsis.glob("helpers/*.nsh")):
    plain = re.findall(r'MessageBox\s+[A-Z_|]+\s+"(?!\$)[^"]*"', path.read_text(encoding="utf-8"))
    assert not plain, f"{path.name}: messages without translation: {plain}"
names = [set(re.findall(r"^\$\{LangFileString\} (\w+)", (nsis / f"languages/{name}Extra.nsh").read_text(encoding="utf-8"), re.M))
         for name in ("English", "Russian")]
assert names[0] == names[1], f"setup texts in one language only: {names[0] ^ names[1]}"
# The box for the description of a component holds two lines
for name in ("English", "Russian"):
    source = (nsis / f"languages/{name}Extra.nsh").read_text(encoding="utf-8")
    for key, text in re.findall(r'^\$\{LangFileString\} (Desc_\w+)\s+(?:\\\n\s*)?"(.*)"$', source, re.M):
        assert len(text) <= 90, f"{name}Extra.nsh: {key} is cut off in the setup: {len(text)} characters"
