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

    def test_style_module_singletons_match_the_qml_pragmas(self):
        # A QML component can instantiate from disk but fail at runtime when
        # qmldir registers it as a singleton in the packaged Qt plugin.
        autotools = (QT / "Makefile.am").read_text()
        meson = (QT / "meson.build").read_text().split("'name' : 'VLC.Style'", 1)[1]
        meson = meson.split("qml_modules +=", 1)[0]
        qml_pattern = r"style/[A-Za-z0-9_]+[.]qml"
        files = {"style/" + f.name for f in (QT / "style").glob("*.qml")}
        singletons = {
            f for f in files
            if re.search(r"^\s*pragma Singleton\s*$", (QT / f).read_text(), re.MULTILINE)
        }
        for au, ms, expected in (
            ("QML", "sources", files - singletons),
            ("Singleton_QML", "singletons", singletons),
        ):
            with self.subTest(manifest=au):
                au_text = autotools.split(f"libqml_module_style_a_{au} =", 1)[1]
                au_text = au_text.split("\nlibqml_module_style_a_", 1)[0]
                ms_text = meson.split(f"'{ms}': files(", 1)[1].split(")", 1)[0]
                self.assertEqual(set(re.findall(qml_pattern, au_text)), expected)
                self.assertEqual(set(re.findall(qml_pattern, ms_text)), expected)

    def test_terrikon_moc_inputs_in_both_builds(self):
        autotools = set(re.findall(r"\b(terrikon/\w+)\.moc\.cpp", (QT / "Makefile.am").read_text()))
        meson_text = (QT / "meson.build").read_text().split("moc_headers = files(", 1)[1]
        meson = set(re.findall(r"\b(terrikon/\w+)\.hpp", meson_text.split("\n)", 1)[0]))
        self.assertEqual(autotools, meson)
        for header in meson:
            self.assertRegex((QT / (header + ".hpp")).read_text(), r"\bQ_(OBJECT|GADGET)\b")


if __name__ == "__main__":
    unittest.main()
