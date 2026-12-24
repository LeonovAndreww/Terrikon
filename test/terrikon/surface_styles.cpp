// SPDX-License-Identifier: GPL-2.0-or-later
// Player styles as JSON files: parsing, checks and fallback, inheritance,
// the user folder, and that the built-in files match the former code.
#include "surface_styles_fixture.hpp"
#include "../../modules/gui/qt/style/surface_style_registry.hpp"

#include <QGuiApplication>
#include <QJsonDocument>
#include <QMetaProperty>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QTemporaryDir>
#include <QTranslator>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>

namespace
{
int checks = 0;

void require(bool condition, const QString &what)
{
    ++checks;
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", qPrintable(what));
        std::exit(1);
    }
}

QString repo;

QByteArray json(const char *text) { return QByteArray(text); }

int builtinCount()
{
    return QDir(builtinStyleDir(repo)).entryList({QStringLiteral("*.json")}, QDir::Files).size();
}

SurfaceStyleCatalog withBuiltins()
{
    SurfaceStyleCatalog catalog;
    addBuiltinStyles(catalog, repo);
    return catalog;
}

// One user file next to the built-in styles.
SurfaceStyleCatalog withUserFile(const QString &id, const QByteArray &data)
{
    auto catalog = withBuiltins();
    catalog.addFile(id, data, false, id + QStringLiteral(".json"));
    catalog.resolve();
    return catalog;
}

void expectRejected(const char *what, const QString &id, const QByteArray &data, const char *message)
{
    const auto catalog = withUserFile(id, data);
    const QString label = QString::fromLatin1(what);
    require(!catalog.find(id) || catalog.find(id)->builtin, label + ": the broken style must be left out");
    require(catalog.errors().size() == 1, label + ": one message, got " + catalog.errors().join(QStringLiteral(" | ")));
    require(catalog.errors().constFirst().contains(QString::fromUtf8(message)),
            label + ": message \"" + catalog.errors().value(0) + "\" lacks \"" + QString::fromUtf8(message) + "\"");
    require(catalog.errors().constFirst().startsWith(id + QStringLiteral(".json: ")),
            label + ": the message names the file");
    require(catalog.styles().size() == builtinCount(), label + ": the other styles still work");
    require(catalog.effective(id).id == QStringLiteral("classic"), label + ": falls back to the default style");
}

void builtins()
{
    auto catalog = withBuiltins();
    catalog.resolve();
    require(catalog.errors().isEmpty(), "built-in styles load: " + catalog.errors().join(QStringLiteral(" | ")));
    QStringList ids;
    for (const auto &style : catalog.styles())
    {
        ids << style.id;
        require(style.builtin, style.id + " is built in");
        require(style.minimumContrast() >= 4.5, style.id + " keeps text contrast at 4.5:1");
    }
    require(ids == QStringList({"classic", "mono", "frosted", "fluid", "layered", "graphite"}),
            "built-in order: " + ids.join(QLatin1Char(',')));
    require(catalog.find(QStringLiteral("fluid"))->name(QStringLiteral("ru_RU")) == QString::fromUtf8("Текучий"),
            "localized names");
    require(catalog.find(QStringLiteral("fluid"))->name(QStringLiteral("de_DE")) == QStringLiteral("Fluid"),
            "English names are the fallback");
    const auto *graphite = catalog.find(QStringLiteral("graphite"));
    require(graphite->glass && graphite->primaryText == Qt::white, "the new style is glass with white text");
    for (const QColor &c : {graphite->tint, graphite->surfaceColor})
        require(std::max({c.red(), c.green(), c.blue()}) - std::min({c.red(), c.green(), c.blue()}) <= 4,
                "the new style stays colorless");
}

void errors()
{
    expectRejected("invalid JSON", "broken", json("{ \"schema\": 1, "), "not valid JSON");
    expectRejected("not an object", "array", json("[1, 2]"), "one JSON object");
    expectRejected("no schema", "noschema", json(R"({"name": "x"})"), "\"schema\" must be the format version");
    expectRejected("newer schema", "future", json(R"({"schema": 2, "name": "x"})"), "made for a newer Terrikon");
    expectRejected("no name", "noname", json(R"({"schema": 1})"), "\"name\" must be a text");
    expectRejected("unknown key", "typo", json(R"({"schema": 1, "name": "x", "surfase": {}})"),
                   "unknown parameter \"surfase\"");
    expectRejected("unknown nested key", "typo2", json(R"({"schema": 1, "name": "x", "surface": {"colour": "#000000"}})"),
                   "unknown parameter \"surface.colour\"");
    expectRejected("bad color", "color", json(R"({"schema": 1, "name": "x", "surface": {"color": "red"}})"),
                   "\"surface.color\" must be a color");
    expectRejected("out of range", "range", json(R"({"schema": 1, "name": "x", "surface": {"radius": 400}})"),
                   "\"surface.radius\" must be a number from 0 to 32");
    expectRejected("wrong type", "type", json(R"({"schema": 1, "name": "x", "surface": {"followsOpacity": "yes"}})"),
                   "\"surface.followsOpacity\" must be true or false");
    expectRejected("missing base", "orphan", json(R"({"schema": 1, "name": "x", "base": "nowhere"})"),
                   "the base style \"nowhere\" does not exist");
    expectRejected("low contrast", "pale", json(R"({"schema": 1, "name": "x", "text": {"primary": "#303030"}})"),
                   "text contrast");
    expectRejected("glass over white", "clear", json(R"({"schema": 1, "name": "x", "base": "fluid", "glass": {"tintOpacity": 0.2}})"),
                   "text contrast");
    expectRejected("built-in id", "classic", json(R"({"schema": 1, "name": "x"})"), "name of a built-in style");
    expectRejected("file name", "My Style", json(R"({"schema": 1, "name": "x"})"), "the file name must use only");
    expectRejected("glass that follows opacity", "mixed",
                   json(R"({"schema": 1, "name": "x", "base": "fluid", "surface": {"followsOpacity": true}})"),
                   "cannot also follow");

    // A loop breaks both styles and nothing else.
    auto catalog = withBuiltins();
    catalog.addFile(QStringLiteral("a"), json(R"({"schema": 1, "name": "A", "base": "b"})"), false, QStringLiteral("a.json"));
    catalog.addFile(QStringLiteral("b"), json(R"({"schema": 1, "name": "B", "base": "a"})"), false, QStringLiteral("b.json"));
    catalog.resolve();
    require(!catalog.find(QStringLiteral("a")) && !catalog.find(QStringLiteral("b")), "loops are left out");
    require(catalog.errors().size() == 2 && catalog.errors().constFirst().contains(QStringLiteral("loop")),
            "loops are reported: " + catalog.errors().join(QStringLiteral(" | ")));
    require(catalog.styles().size() == builtinCount(), "a loop leaves the other styles");

    // Even without any usable file the default stays drawable.
    SurfaceStyleCatalog empty;
    empty.resolve();
    const auto &resort = empty.effective(QStringLiteral("anything"));
    require(resort.id == QStringLiteral("classic") && resort.surfaceColor.alpha() == 255
            && resort.minimumContrast() >= 4.5, "last-resort style is opaque and legible");
}

void inheritance()
{
    // Only a color: everything else comes from the default style.
    auto catalog = withUserFile(QStringLiteral("tiny"),
                                json(R"({"schema": 1, "name": "Tiny", "surface": {"color": "#102030"}})"));
    const auto *tiny = catalog.find(QStringLiteral("tiny"));
    const auto *classic = catalog.find(QStringLiteral("classic"));
    require(tiny && tiny->base == QStringLiteral("classic"), "the default style is the implicit base");
    require(tiny->surfaceColor == QColor(QStringLiteral("#102030")), "own value wins");
    auto expected = classic->toVariant();
    expected[QStringLiteral("id")] = QStringLiteral("tiny");
    expected[QStringLiteral("surfaceColor")] = QColor(QStringLiteral("#102030"));
    require(tiny->toVariant() == expected, "missing values come from the base");
    require(tiny->name() == QStringLiteral("Tiny") && tiny->order == 1000, "name and order are not inherited");

    // Partial sections merge key by key, through two levels.
    catalog = withUserFile(QStringLiteral("deep"),
                           json(R"({"schema": 1, "name": "Deep", "base": "layered", "glass": {"highlight": 0.3}})"));
    const auto *deep = catalog.find(QStringLiteral("deep"));
    const auto *layered = catalog.find(QStringLiteral("layered"));
    require(deep && deep->glass && deep->highlight == 0.3, "nested override");
    require(deep->tint == layered->tint && deep->band == layered->band && deep->radius == layered->radius,
            "the rest of a section is inherited (layered's own base is frosted)");

    // null removes the glass of the base.
    catalog = withUserFile(QStringLiteral("flat"), json(R"({"schema": 1, "name": "Flat", "base": "fluid", "glass": null})"));
    const auto *flat = catalog.find(QStringLiteral("flat"));
    require(flat && !flat->glass && !flat->translucent() && flat->radius == 17, "\"glass\": null turns glass off");

    // User styles can build on each other.
    catalog = withBuiltins();
    catalog.addFile(QStringLiteral("parent"), json(R"({"schema": 1, "name": "P", "base": "mono", "surface": {"radius": 20}})"),
                    false, QStringLiteral("parent.json"));
    catalog.addFile(QStringLiteral("child"), json(R"({"schema": 1, "name": "C", "base": "parent"})"),
                    false, QStringLiteral("child.json"));
    catalog.resolve();
    require(catalog.errors().isEmpty() && catalog.find(QStringLiteral("child"))->radius == 20
            && catalog.find(QStringLiteral("child"))->neutralSheets, "chains of user styles");
    require(catalog.styles().constLast().builtin == false, "user styles come after the built-in ones");

    // Export writes a standalone file that reads back the same.
    const auto *child = catalog.find(QStringLiteral("child"));
    const QJsonObject exported = child->standalone();
    require(!exported.contains(QLatin1String("base")) && exported.value(QLatin1String("schema")).toInt() == 1,
            "exported files are standalone");
    SurfaceStyleCatalog fresh;
    fresh.addFile(QStringLiteral("imported"), QJsonDocument(exported).toJson(), false, QStringLiteral("imported.json"));
    addBuiltinStyles(fresh, repo);
    fresh.resolve();
    auto a = child->toVariant(), b = fresh.find(QStringLiteral("imported"))->toVariant();
    a.remove(QStringLiteral("id"));
    b.remove(QStringLiteral("id"));
    require(a == b, "an exported style imports unchanged");
}

void registry()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary folder");
    const QString folder = dir.filePath(QStringLiteral("player-styles"));
    SurfaceStyleRegistry styles(folder);
    require(styles.catalog().styles().size() == builtinCount() && styles.catalog().errors().isEmpty(),
            "built-in styles come from the Qt resources");
    QString error;
    const QJsonObject mine{{"schema", 1}, {"name", "Night owl"}, {"base", "fluid"},
                           {"surface", QJsonObject{{"radius", 24}}}};
    const QString id = styles.freeId(QStringLiteral("Night owl"));
    require(id == QStringLiteral("night-owl"), "ids come from names: " + id);
    require(styles.save(id, mine, &error), "save: " + error);
    require(QFileInfo::exists(folder + QStringLiteral("/night-owl.json")), "saved in the profile folder");
    require(styles.catalog().find(id) && styles.catalog().find(id)->radius == 24, "saved styles are available at once");
    require(styles.freeId(QStringLiteral("Night owl")) == QStringLiteral("night-owl-2"), "ids stay unique");
    require(styles.freeId(QStringLiteral("Classic")) == QStringLiteral("classic-2"), "built-in ids are never reused");
    require(!styles.save(QStringLiteral("classic"), mine, &error), "built-in styles cannot be overwritten");
    QJsonObject pale = mine;
    pale.insert(QStringLiteral("text"), QJsonObject{{"primary", "#404040"}});
    require(!styles.save(id, pale, &error) && error.contains(QStringLiteral("contrast")), "bad styles are not saved");
    require(styles.catalog().find(id)->radius == 24, "a refused save keeps the previous file");

    const QString exported = dir.filePath(QStringLiteral("shared.json"));
    require(styles.exportTo(id, exported, &error), "export: " + error);
    const QString imported = styles.import(exported, &error);
    require(imported == QStringLiteral("night-owl-2"), "import gets a free id: " + imported + error);
    QFile broken(dir.filePath(QStringLiteral("broken.json")));
    require(broken.open(QIODevice::WriteOnly) && broken.write("{\"schema\": 1,") > 0, "broken file");
    broken.close();
    require(styles.import(broken.fileName(), &error).isEmpty() && error.contains(QStringLiteral("JSON")),
            "a broken file is refused on import: " + error);

    // A file broken behind the player's back is skipped with a message.
    QFile edited(folder + QStringLiteral("/night-owl.json"));
    require(edited.open(QIODevice::WriteOnly | QIODevice::Truncate) && edited.write("not json") > 0, "break a file");
    edited.close();
    styles.reload();
    require(!styles.catalog().find(id) && styles.catalog().errors().size() == 1
            && styles.catalog().errors().constFirst().contains(QStringLiteral("night-owl.json")),
            "a broken user file is reported");
    require(styles.catalog().effective(id).id == QStringLiteral("classic"), "and replaced by the default style");
    require(styles.catalog().find(imported), "the other user styles still work");
    require(styles.remove(imported, &error) && !styles.catalog().find(imported), "delete: " + error);
    require(!styles.remove(QStringLiteral("fluid"), &error), "built-in styles cannot be deleted");

    // A style other styles are based on: kept while they need it.
    const QJsonObject parent{{"schema", 1}, {"name", "Dusk"}, {"base", "classic"}};
    const QJsonObject child{{"schema", 1}, {"name", "Dusk light"}, {"base", "dusk"},
                            {"text", QJsonObject{{"primary", "#c8c8c8"}, {"secondary", "#c8c8c8"}}}};
    require(styles.save(QStringLiteral("dusk"), parent, &error), "save the parent: " + error);
    require(styles.save(QStringLiteral("dusk-light"), child, &error), "save the child: " + error);
    require(!styles.remove(QStringLiteral("dusk"), &error) && error.contains(QStringLiteral("dusk-light"))
            && styles.catalog().find(QStringLiteral("dusk")), "a parent is not deleted under its child: " + error);
    // Light panels with dark text are fine for the parent, not for the
    // light text of the child: refused, the former parent stays.
    QJsonObject light = parent;
    light.insert(QStringLiteral("surface"), QJsonObject{{"color", "#f2f2f2"}});
    light.insert(QStringLiteral("notice"), QJsonObject{{"color", "#f2f2f2"}});
    light.insert(QStringLiteral("text"), QJsonObject{{"primary", "#101010"}, {"secondary", "#202020"}});
    require(!styles.save(QStringLiteral("dusk"), light, &error) && error.contains(QStringLiteral("dusk-light")),
            "a change that breaks a child is refused: " + error);
    require(styles.catalog().find(QStringLiteral("dusk-light"))
            && styles.catalog().find(QStringLiteral("dusk"))->surfaceColor == styles.catalog().find(QStringLiteral("classic"))->surfaceColor,
            "and the former parent file is back");
    require(styles.remove(QStringLiteral("dusk-light"), &error) && styles.remove(QStringLiteral("dusk"), &error),
            "children first, then the parent: " + error);
}

// Every token the former switch produced must come out the same from the files.
void legacyValues()
{
    QQmlEngine engine;
    QQmlComponent legacy(&engine, QUrl::fromLocalFile(repo + QStringLiteral("/test/terrikon/legacy_player_surface_tokens.qml")));
    QQmlComponent current(&engine, QUrl::fromLocalFile(repo + QStringLiteral("/modules/gui/qt/style/qml/PlayerSurfaceTokens.qml")));
    require(legacy.isReady(), "legacy tokens load: " + legacy.errorString());
    require(current.isReady(), "tokens load: " + current.errorString());
    const QVariantMap styles = builtinStyleValues(repo);
    int compared = 0, maxDelta = 0;
    for (const char *preset : {"classic", "mono", "frosted", "fluid", "layered"})
        for (double scale : {1.0, 1.25, 2.0})
            for (double panel : {0.0, 0.5, 0.8, 1.0})
                for (double overlay : {0.0, 0.35, 0.9, 1.0})
                    for (double transparency : {0.0, 0.4, 1.0})
                    {
                        const QVariantMap common{{"scale", scale}, {"panelOpacity", panel},
                                                 {"overlayOpacity", overlay}, {"transparency", transparency}};
                        QVariantMap old = common, now = common;
                        old.insert(QStringLiteral("preset"), QString::fromLatin1(preset));
                        now.insert(QStringLiteral("style"), styles.value(QString::fromLatin1(preset)));
                        std::unique_ptr<QObject> a(legacy.createWithInitialProperties(old));
                        std::unique_ptr<QObject> b(current.createWithInitialProperties(now));
                        require(a && b, "token objects");
                        const QMetaObject *meta = a->metaObject();
                        for (int i = meta->propertyOffset(); i < meta->propertyCount(); ++i)
                        {
                            const QString name = QString::fromLatin1(meta->property(i).name());
                            if (name == QLatin1String("preset") || name == QLatin1String("material")
                                || name == QLatin1String("monochrome"))
                                continue;
                            const QVariant x = meta->property(i).read(a.get());
                            const QVariant y = b->property(qPrintable(name));
                            const QString where = QStringLiteral("%1.%2 (scale %3, panel %4, overlay %5, transparency %6)")
                                .arg(QString::fromLatin1(preset), name).arg(scale).arg(panel).arg(overlay).arg(transparency);
                            require(y.isValid(), where + " exists");
                            if (x.metaType() == QMetaType::fromType<QColor>())
                            {
                                const QColor p = x.value<QColor>(), q = y.value<QColor>();
                                const int delta = std::max({std::abs(p.red() - q.red()), std::abs(p.green() - q.green()),
                                                            std::abs(p.blue() - q.blue()), std::abs(p.alpha() - q.alpha())});
                                maxDelta = std::max(maxDelta, delta);
                                require(delta == 0, where + ": " + p.name(QColor::HexArgb) + " became " + q.name(QColor::HexArgb));
                            }
                            else
                                require(std::abs(x.toDouble() - y.toDouble()) < 1e-9 || x == y,
                                        where + ": " + x.toString() + " became " + y.toString());
                            ++compared;
                        }
                        for (const char *base : {"#f7f7f8", "#242930"})
                        {
                            QColor p, q;
                            require(QMetaObject::invokeMethod(a.get(), "sheetFill", Q_RETURN_ARG(QColor, p), Q_ARG(QColor, QColor(base)))
                                    && QMetaObject::invokeMethod(b.get(), "sheetFill", Q_RETURN_ARG(QColor, q), Q_ARG(QColor, QColor(base))),
                                    "sheetFill can be called");
                            require(p == q && p.isValid(), QStringLiteral("%1 sheetFill(%2)").arg(QString::fromLatin1(preset), QString::fromLatin1(base)));
                        }
                    }
    std::printf("legacy comparison: %d token values identical in 8-bit color, max difference %d\n", compared, maxDelta);
}
}

namespace
{
// Shows which texts pass through the translation
struct MarkTranslator : QTranslator
{
    bool isEmpty() const override { return false; }
    QString translate(const char *, const char *source, const char *, int) const override
    {
        return QStringLiteral("[") + QString::fromUtf8(source) + QStringLiteral("]");
    }
};

void translations()
{
    const auto description = QStringLiteral("description");
    auto plain = withBuiltins();
    plain.resolve();
    require(plain.styles().size() == builtinCount(), "the built-in styles are compared");
    MarkTranslator translator;
    QCoreApplication::installTranslator(&translator);
    const auto catalog = withUserFile(QStringLiteral("mine"),
        json(R"({"schema": 1, "name": "Mine", "description": "My words"})"));
    for (const auto &style : plain.styles())
    {
        const auto *shown = catalog.find(style.id);
        const QString text = style.document.value(description).toString();
        require(!text.isEmpty() && shown->document.value(description).toString() == QStringLiteral("[%1]").arg(text),
                style.id + ": the description is translated");
        require(shown->standalone() == style.standalone(), style.id + ": the exported file is not translated");
    }
    require(catalog.find(QStringLiteral("mine"))->document.value(description).toString() == QStringLiteral("My words"),
            "the words of a user are kept");
    expectRejected("translated message", "typo", json(R"({"schema": 1, "name": "x", "surfase": {}})"),
                   "[unknown parameter \"surfase\"]");
    QCoreApplication::removeTranslator(&translator);
}
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    require(argc == 2, "usage: surface_styles REPO");
    repo = QString::fromLocal8Bit(argv[1]);
    builtins();
    errors();
    inheritance();
    registry();
    translations();
    legacyValues();
    std::printf("PASS: %d checks\n", checks);
    return 0;
}
