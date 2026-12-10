#include "../../modules/gui/qt/terrikon/update_assets.hpp"

#include <cassert>

int main()
{
    const auto tag = QStringLiteral("v4.0.0-terrikon.5");
    const auto installer = QStringLiteral("Terrikon-4.0.0-terrikon.5-win64-setup.exe");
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
    assert(terrikon::windowsUpdateAssets(release({ sha, setup }), tag).setupName == installer);
    assert(terrikon::windowsUpdateAssets(release({ setup }), tag).size == 0);
    assert(terrikon::windowsUpdateAssets(release({ setup, setup, sha }), tag).size == 0);
    assert(terrikon::windowsUpdateAssets(release({ setup, sha, sha }), tag).size == 0);
    const auto wrongRelease = makeAsset(installer, root + QStringLiteral("other.exe"), 20);
    assert(terrikon::windowsUpdateAssets(release({ wrongRelease, sha }), tag).size == 0);
    const auto oversized = makeAsset(installer, root + installer, terrikon::maxInstallerBytes + 1);
    assert(terrikon::windowsUpdateAssets(release({ oversized, sha }), tag).size == 0);
}
