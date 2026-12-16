import os
from pathlib import Path
import sys
import argparse
from xml.sax.saxutils import escape, quoteattr

def genQrc(out, files, prefix):
    out.write(f'''<RCC>
  <qresource prefix="{prefix}">
''')
    for f in files:
        alias = os.path.basename(f)
        abspath = os.path.abspath(f)
        out.write(f'    <file alias={quoteattr(alias)}>{escape(abspath)}</file>\n')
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
    parser.add_argument("--json-directory", type=Path, help="embed every JSON file in this directory")
    parser.add_argument("--depfile", type=Path, help="track the JSON directory and its files for Ninja")

    args = parser.parse_args()
    if args.json_directory:
        files = sorted(args.json_directory.glob('*.json'))
    else:
        files = [os.path.join(args.srcdir, relpath) for relpath in args.sources[0]]
    prefix = os.path.join("/", args.prefix)

    #ensure outdir exists
    os.makedirs(os.path.dirname(args.output), exist_ok=True)

    with open(args.output, "w+", encoding="utf-8") as fd:
        genQrc(fd, files, prefix)

    if args.depfile:
        def dep_path(path):
            return Path(path).as_posix().replace(' ', r'\ ').replace('#', r'\#').replace('$', '$$')

        dependencies = ' '.join(dep_path(p.resolve()) for p in [args.json_directory, *files])
        args.depfile.write_text(f'{dep_path(args.output)}: {dependencies}\n', encoding='utf-8')
