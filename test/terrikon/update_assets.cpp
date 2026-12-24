#include "../../modules/gui/qt/terrikon/update_assets.hpp"

#include <cassert>

int main()
{
    const auto tag = QStringLiteral("v4.0.0-terrikon.5");
    using Variant = terrikon::WindowsPackageVariant;
    assert(terrikon::windowsPackageVariant(QStringLiteral("normal")) == Variant::Normal);
    assert(terrikon::windowsPackageVariant(QStringLiteral("legacy")) == Variant::Legacy);
    assert(terrikon::windowsPackageVariant(QStringLiteral("LEGACY")) == Variant::Unknown);
    assert(terrikon::windowsPackageVariant({}) == Variant::Unknown);
    for (const int minor : {1, 2, 3})
    {
        assert(terrikon::windowsUpdateVariant(Variant::Normal, Variant::Normal, 6, minor) == Variant::Unknown);
        assert(terrikon::windowsUpdateVariant(Variant::Legacy, Variant::Legacy, 6, minor) == Variant::Legacy);
    }
    assert(terrikon::windowsUpdateVariant(Variant::Legacy, Variant::Legacy, 10, 0) == Variant::Legacy);
    assert(terrikon::windowsUpdateVariant(Variant::Normal, Variant::Normal, 10, 0) == Variant::Normal);
    assert(terrikon::windowsUpdateVariant(Variant::Normal, Variant::Legacy, 10, 0) == Variant::Unknown);
    assert(terrikon::windowsUpdateVariant(Variant::Legacy, Variant::Normal, 6, 1) == Variant::Unknown);
    assert(terrikon::windowsUpdateVariant(Variant::Legacy, Variant::Unknown, 6, 1) == Variant::Unknown);
    assert(terrikon::windowsUpdateVariant(Variant::Unknown, Variant::Normal, 10, 0) == Variant::Unknown);
    assert(terrikon::windowsUpdateVariant(Variant::Legacy, Variant::Legacy, -1, -1) == Variant::Unknown);

    const auto installer = QStringLiteral("Terrikon-4.0.0-terrikon.5-win64-normal-setup.exe");
    const auto legacy = QStringLiteral("Terrikon-4.0.0-terrikon.5-win64-legacy-setup.exe");
    const auto old = QStringLiteral("Terrikon-4.0.0-terrikon.5-win64-setup.exe");
    const auto checksum = QStringLiteral("SHA256SUMS.txt");
    const auto root = QStringLiteral("https://github.com/LeonovAndreww/Terrikon/releases/download/v4.0.0-terrikon.5/");
    const auto makeAsset = [](const QString &name, const QString &url, qint64 bytes) {
        return QJsonObject{ { QStringLiteral("name"), name },
                            { QStringLiteral("browser_download_url"), url },
                            { QStringLiteral("size"), bytes } };
    };
    const auto setup = makeAsset(installer, root + installer, 64526487);
    const auto sha = makeAsset(checksum, root + checksum, 219);
    const auto release = [](QJsonArray a) { return QJsonObject{ { QStringLiteral("assets"), a } }; };
    const auto legacySetup = makeAsset(legacy, root + legacy, 60000000);
    const auto oldSetup = makeAsset(old, root + old, 62000000);
    const auto assets = [&](QJsonArray list, Variant variant,
                            const QString &arch = QStringLiteral("win64")) {
        return terrikon::windowsUpdateAssets(release(list), tag, variant, arch);
    };
    assert(assets({sha, setup, legacySetup, oldSetup}, Variant::Normal).setupName == installer);
    assert(assets({sha, setup, legacySetup, oldSetup}, Variant::Legacy).setupName == legacy);
    assert(assets({sha, setup, legacySetup}, Variant::Unknown).size == 0);
    assert(assets({sha, setup, oldSetup}, Variant::Legacy).size == 0);
    assert(assets({sha, legacySetup, oldSetup}, Variant::Normal).size == 0);
    assert(assets({sha, oldSetup}, Variant::Normal).size == 0);
    assert(assets({sha, oldSetup}, Variant::Legacy).size == 0);
    assert(assets({setup}, Variant::Normal).size == 0);
    assert(assets({setup, setup, sha}, Variant::Normal).size == 0);
    assert(assets({legacySetup, legacySetup, sha}, Variant::Legacy).size == 0);
    assert(assets({setup, sha, sha}, Variant::Normal).size == 0);
    const auto wrongRelease = makeAsset(installer, root + QStringLiteral("other.exe"), 20);
    assert(assets({wrongRelease, sha}, Variant::Normal).size == 0);
    const auto oversized = makeAsset(installer, root + installer, terrikon::maxInstallerBytes + 1);
    assert(assets({oversized, sha}, Variant::Normal).size == 0);

    // Each architecture only gets its own installer
    const auto arm = QStringLiteral("winarm64");
    const auto armInstaller = QStringLiteral("Terrikon-4.0.0-terrikon.5-winarm64-normal-setup.exe");
    const auto armSetup = makeAsset(armInstaller, root + armInstaller, 61000000);
    assert(assets({sha, setup, legacySetup, armSetup}, Variant::Normal).setupName == installer);
    assert(assets({sha, setup, legacySetup, armSetup}, Variant::Normal, arm).setupName == armInstaller);
    assert(assets({sha, armSetup}, Variant::Normal).size == 0);
    assert(assets({sha, setup, oldSetup}, Variant::Normal, arm).size == 0);
    assert(assets({sha, setup, armSetup}, Variant::Normal, QString()).size == 0);
    // Without a name, the one of this build is used
    assert(terrikon::windowsUpdateAssets(release({sha, setup, armSetup}), tag, Variant::Normal).setupName
           == assets({sha, setup, armSetup}, Variant::Normal,
                     QString::fromLatin1(terrikon::windowsArch)).setupName);
}
