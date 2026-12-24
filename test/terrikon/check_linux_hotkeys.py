#!/usr/bin/env python3
"""Qt key-event regression: simulate the XKB native codes from Qt XCB/Wayland.

The platform identification is substituted so this can run without a compositor.
This is not a native keyboard injection test.
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
src = (root / "modules/gui/qt/util/vlchotkeyconverter.cpp").read_text()
begin = src.index("Qt::Key layoutIndependentKey(")
if "static Qt::Key layoutIndependentXkbKey" in src:
    begin = src.index("#if defined(Q_OS_LINUX)\n/* Qt XCB")
end = src.index("int qtEventToVLCKey", begin)
code = r'''
#include <QGuiApplication>
#include <QKeyEvent>
#include <QString>
#include <QDebug>
static QString backend;
struct Platform { static QString platformName() { return backend; } };
#define QGuiApplication Platform
''' + src[begin:end] + r'''
#undef QGuiApplication
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    auto check = [](int key, quint32 code, int expected,
                    Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, key, modifiers, code, 0, 0,
                        key < 0x10000 ? QString(QChar(key)) : QString());
        if (layoutIndependentKey(Qt::Key(event.key()), event.nativeScanCode()) != expected) {
            qCritical() << backend << key << code << "expected" << expected;
            std::exit(1);
        }
        Q_ASSERT(event.key() == key && event.modifiers() == modifiers);
    };
    for (auto name : {"xcb", "wayland", "wayland-egl"}) {
        backend = QString::fromLatin1(name);
        check(0x0424, 38, Qt::Key_A);
        check(0x0410, 41, Qt::Key_F, Qt::ControlModifier);
        check(0x0426, 25, Qt::Key_W, Qt::ShiftModifier);
        check(0x0425, 34, Qt::Key_BracketLeft);
        check(0x042A, 35, Qt::Key_BracketRight);
        check(0x0416, 47, Qt::Key_Semicolon);
        check(0x042D, 48, Qt::Key_Apostrophe);
        check(0x0401, 49, Qt::Key_QuoteLeft);
        check(0x0411, 59, Qt::Key_Comma);
        check(0x042E, 60, Qt::Key_Period);
        check(Qt::Key_Q, 38, Qt::Key_Q); // AZERTY unchanged
        check(0x00c9, 38, 0x00c9);      // accented Latin unchanged
        check(Qt::Key_Escape, 38, Qt::Key_Escape);
        check(Qt::Key_MediaPlay, 38, Qt::Key_MediaPlay);
        check(0x0424, 0, 0x0424);       // synthetic / unknown scans
        check(0x0424, 255, 0x0424);
        check(0x03a6, 38, 0x03a6);      // non-Cyrillic unchanged
    }
    backend = QStringLiteral("offscreen");
    check(0x0424, 38, 0x0424);
    qInfo("Linux keyboard mapping fixture passed");
}
'''
def flags(name, kind):
    return shlex.split(os.environ[name]) if name in os.environ else subprocess.check_output(
        ["pkg-config", kind, "Qt6Gui"], text=True).split()
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "keys.cpp"
    exe = Path(tmp) / "keys"
    source.write_text(code)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    *flags("QT_CFLAGS", "--cflags"), str(source),
                    *flags("QT_LIBS", "--libs"), "-o", str(exe)], check=True)
    subprocess.run([str(exe), "-platform", "offscreen"], check=True)
