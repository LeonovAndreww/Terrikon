"""Write a Qt resource manifest whose dependencies resolve out of tree."""

from pathlib import Path
import sys
from xml.etree import ElementTree as ET


def generate(source: Path, output: Path) -> None:
    qrc = ET.parse(source)
    for entry in qrc.iter("file"):
        name = entry.text
        if name is None:
            raise ValueError("Empty resource path")
        # Keep the Qt lookup name (including any explicit alias) unchanged.
        if "alias" not in entry.attrib:
            entry.set("alias", name)
        entry.text = str((source.parent / name).resolve())
    qrc.write(output, encoding="utf-8")


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
