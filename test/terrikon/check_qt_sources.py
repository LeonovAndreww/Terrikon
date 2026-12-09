"""Check that Terrikon's Qt sources and moc inputs agree across build systems."""

from pathlib import Path
import re
import unittest


QT = Path(__file__).resolve().parents[2] / "modules" / "gui" / "qt"


class QtSourcesTest(unittest.TestCase):
    def test_terrikon_sources_in_both_builds(self):
        source = r"\b(terrikon/\w+\.cpp)\b"
        autotools = set(re.findall(source, (QT / "Makefile.am").read_text()))
        meson = set(re.findall(source, (QT / "meson.build").read_text()))
        self.assertEqual(autotools, meson)

    def test_terrikon_moc_inputs_in_both_builds(self):
        autotools = set(re.findall(r"\b(terrikon/\w+)\.moc\.cpp", (QT / "Makefile.am").read_text()))
        meson_text = (QT / "meson.build").read_text().split("moc_headers = files(", 1)[1]
        meson = set(re.findall(r"\b(terrikon/\w+)\.hpp", meson_text.split("\n)", 1)[0]))
        self.assertEqual(autotools, meson)
        for header in meson:
            self.assertRegex((QT / (header + ".hpp")).read_text(), r"\bQ_(OBJECT|GADGET)\b")


if __name__ == "__main__":
    unittest.main()
