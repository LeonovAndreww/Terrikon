// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../modules/gui/qt/terrikon/player_styles.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QTemporaryDir>
#include <cmath>

using namespace Terrikon;

#define CHECK(expression) do { if (!(expression)) qFatal("Line %d: %s", __LINE__, #expression); } while (false)

void put(const QString &p, const QByteArray &data)
{
    QFile f(p);
    CHECK(f.open(QIODevice::WriteOnly));
    CHECK(f.write(data) == data.size());
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    CHECK(argc == 2);
    const auto builtinFile = QString::fromLocal8Bit(argv[1]);
    QTemporaryDir profile;
    CHECK(profile.isValid());
    const auto file = [&](const char *name) { return QDir(profile.path()).filePath(QLatin1String(name)); };
    PlayerStyles catalog(profile.path(), builtinFile);
    CHECK(catalog.errors().isEmpty());
    CHECK(catalog.entries().size() >= 5);
    CHECK(catalog.style("classic").style.mode == PlayerStyle::Classic);
    CHECK(catalog.style("mono").style.mode == PlayerStyle::Mono);
    struct Expected { const char *id, *fallback; double r, g, b, alpha, rim, band, displacement, specular, radius; };
    const Expected legacy[] = {
        {"frosted", "#202631", .08, .10, .14, .72, .24, 0, 0, 0, 10},
        {"fluid", "#1a2534", .05, .08, .13, .74, .20, 15, 7, .14, 17},
        {"layered", "#262a38", .12, .14, .19, .92, .16, 0, 0, 0, 8},
    };
    for (const auto &e : legacy)
    {
        const auto &style = catalog.style(e.id).style;
        CHECK(style.mode == PlayerStyle::Glass);
        CHECK(style.tint == QColor::fromRgbF(e.r, e.g, e.b, e.alpha));
        CHECK(style.fallback == QColor(e.fallback));
        CHECK(style.rim == e.rim && style.band == e.band && style.displacement == e.displacement);
        CHECK(style.specular == e.specular && style.radius == e.radius);
    }
    put(file("bad.json"), "{bad");
    put(file("legacy.json"), R"({"version":0,"id":"legacy","name":"Old"})");
    put(file("good.json"), R"({"version":1,"id":"good","name":"Good","extends":"fluid","surface":{"radius":20}})");
    put(file("cycle1.json"), R"({"version":1,"id":"cycle1","name":"First","extends":"cycle2"})");
    put(file("cycle2.json"), R"({"version":1,"id":"cycle2","name":"Second","extends":"cycle1"})");
    put(file("bright.json"), R"({"version":1,"id":"bright","name":"Bright","extends":"fluid","surface":{"fallback":"#eeeeee"}})");
    put(file("duplicate.json"), R"({"version":1,"id":"mono","name":"Counterfeit"})");
    catalog.reload();
    CHECK(catalog.errors().size() == 6);
    CHECK(catalog.style("mono").name == "Mono");
    CHECK(catalog.style("bright").id == "classic");
    CHECK(catalog.style("cycle1").id == "classic");
    CHECK(catalog.style("good").style.radius == 20);
    CHECK(catalog.style("good").style.displacement == 7);
    CHECK(catalog.style("good").style.tint == catalog.style("fluid").style.tint);
    QString error;
    const auto custom = catalog.saveStyle({}, "Darker slate", "good",
        {{QStringLiteral("fallback"), QStringLiteral("#10141c")}}, error);
    CHECK(!custom.isEmpty() && error.isEmpty());
    CHECK(catalog.style(custom).style.radius == 20);
    CHECK(!catalog.removeStyle("good", error));
    CHECK(error.contains("Darker slate"));
    const auto exported = file("portable.txt");
    error.clear();
    CHECK(catalog.exportStyle(custom, exported, error));
    QTemporaryDir otherProfile;
    PlayerStyles other(otherProfile.path(), builtinFile);
    const auto imported = other.importStyle(exported, error);
    CHECK(!imported.isEmpty() && error.isEmpty());
    CHECK(other.style(imported).style.tokens() == catalog.style(custom).style.tokens());
    CHECK(catalog.removeStyle(custom, error));
    CHECK(catalog.style(custom).id == "classic");
    CHECK(!catalog.removeStyle("mono", error));
    error.clear();
    CHECK(catalog.saveStyle({}, "Invalid", "classic",
        {{QStringLiteral("radius"), -1}}, error).isEmpty());
    CHECK(!error.isEmpty());
}
