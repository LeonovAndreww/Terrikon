"""Check that Terrikon's Qt sources and moc inputs agree across build systems."""

from pathlib import Path, PurePosixPath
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
        qml_pattern = r"style/(?:[A-Za-z0-9_]+/)*[A-Za-z0-9_]+[.]qml"
        files = {f.relative_to(QT).as_posix() for f in (QT / "style").rglob("*.qml")}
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

    def test_qml_sources_do_not_overlap_the_build_import_links(self):
        # Autotools keeps flat import links at <module>/<basename> in the
        # build tree. If the source uses that relative path, VPATH can
        # pick the link instead, which qmlcachegen cannot match in res.qrc.
        makefile = (QT / "Makefile.am").read_text().replace("\\\n", " ")
        source_lists = re.findall(
            r"^libqml_module_(\w+)_a_(?:Singleton_)?QML[ \t]*\+?=[ \t]*(.*)$",
            makefile, re.MULTILINE,
        )
        self.assertTrue(source_lists)
        for module, sources in source_lists:
            for source in map(PurePosixPath, sources.split()):
                if source.suffix not in (".qml", ".js", ".mjs"):
                    continue
                with self.subTest(module=module, source=source):
                    self.assertNotEqual(source.as_posix().casefold(),
                                        f"{module}/{source.name}".casefold())

    def test_terrikon_moc_inputs_in_both_builds(self):
        autotools = set(re.findall(r"\b(terrikon/\w+)\.moc\.cpp", (QT / "Makefile.am").read_text()))
        meson_text = (QT / "meson.build").read_text()
        # Resolve the production assignment and the named lists it includes.
        # An unanchored suffix can select a test's subset instead.
        lists = {
            name: (prefix, body)
            for name, prefix, body in re.findall(
                r"^(\w+)[ \t]*=[ \t]*((?:\w+[ \t]*\+[ \t]*)*)files\(\n(.*?)^\)",
                meson_text, re.MULTILINE | re.DOTALL,
            )
        }

        def terrikon_headers(name):
            prefix, body = lists[name]
            headers = set(re.findall(r"\b(terrikon/\w+)\.hpp", body))
            for dependency in re.findall(r"\w+", prefix):
                headers.update(terrikon_headers(dependency))
            return headers

        meson = terrikon_headers("moc_headers")
        self.assertEqual(autotools, meson)
        for header in meson:
            self.assertRegex((QT / (header + ".hpp")).read_text(), r"\bQ_(OBJECT|GADGET)\b")


if __name__ == "__main__":
    unittest.main()
