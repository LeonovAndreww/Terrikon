import os
from io import StringIO
import posixpath
from pathlib import Path
import sys
import argparse

def genQrc(out, files, prefix):
    out.write(f'''<RCC>
  <qresource prefix="{prefix}">
''')
    for f in files:
        alias = os.path.basename(f)
        abspath = os.path.abspath(f)
        out.write(f'    <file alias="{alias}">{abspath}</file>\n')
    out.write('''  </qresource>
</RCC>
''')

if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description='This program generates qrc from a list of resources'
    )
    parser.add_argument("-o", "--output", required=True, help="genereated file")
    parser.add_argument("-s", "--srcdir", required=False, default="", help="path to the source directory")
    parser.add_argument("-p", "--prefix", required=False, default="", help="resource prefix")
    parser.add_argument("--sources", action='append', default=[], nargs='*', metavar=("FILE"), help="file to embed")

    args = parser.parse_args()
    files = [os.path.join(args.srcdir, relpath) for relpath in args.sources[0]]
    prefix = posixpath.join("/", args.prefix)

    output = Path(args.output)
    contents = StringIO()
    genQrc(contents, files, prefix)
    manifest = contents.getvalue()
    # Do not invalidate all compiled QML units on an unrelated reconfigure.
    try:
        if output.read_text(encoding="utf-8") == manifest:
            sys.exit(0)
    except FileNotFoundError:
        pass
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(manifest, encoding="utf-8")
