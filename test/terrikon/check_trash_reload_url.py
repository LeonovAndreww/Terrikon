#!/usr/bin/env python3
"""Verify the exact directory MRL sent to the media library after trash."""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
qt = root / "modules/gui/qt/medialibrary"
helper = (qt / "mlhelper.cpp").read_text()
begin = helper.index("QUrl getParentURLFromURL(")
end = helper.index("\n}", begin) + 2
call = re.search(r"const QString parent = getParentURLFromURL\(mrl\).toString\([^;]*;", (qt / "mlmediamodel.cpp").read_text())
assert call, "Expected trash reload parent conversion"
code = r'''
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QUrl>
#include <QDebug>
''' + helper[begin:end] + r'''
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    if (!dir.isValid())
        return 2;
    for (const auto &name : {QStringLiteral("plain"), QStringLiteral("folder with spaces"),
                            QStringLiteral("Русский #100%"), QStringLiteral("a+b%20")})
    {
        // No files are removed. The MRL is the library's string identity.
        const auto folder = dir.filePath(name) + '/';
        const QString mrl = QUrl::fromLocalFile(folder + "video.mkv").toString(QUrl::FullyEncoded);
        ''' + call.group() + r'''
        const auto expected = QUrl::fromLocalFile(folder).toString(QUrl::FullyEncoded);
        if (parent != expected)
        {
            qCritical() << "reload MRL" << parent << "expected" << expected;
            return 1;
        }
        if (QUrl(parent, QUrl::StrictMode).toLocalFile() != folder)
            return 2;
    }
    qInfo("Trash reload MRL encoding passed");
}
'''
def flags(name, kind):
    return shlex.split(os.environ[name]) if name in os.environ else subprocess.check_output(
        ["pkg-config", kind, "Qt6Core"], text=True).split()

with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "reload.cpp"
    app = Path(tmp) / "reload"
    source.write_text(code)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    *flags("QT_CFLAGS", "--cflags"), str(source),
                    *flags("QT_LIBS", "--libs"), "-o", str(app)], check=True)
    subprocess.run([str(app)], check=True)
