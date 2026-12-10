#include "../../modules/gui/qt/terrikon/component_integrity.hpp"

#include <QTemporaryDir>
#include <cassert>

int main()
{
    QTemporaryDir dir;
    assert(dir.isValid());
    const auto package = dir.filePath(QStringLiteral("tool"));
    const auto checksums = dir.filePath(QStringLiteral("sum"));
    const QByteArray payload("component data");
    const auto good = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();
    const auto write = [](const QString &path, const QByteArray &data) {
        QFile file(path);
        assert(file.open(QIODevice::WriteOnly));
        assert(file.write(data) == data.size());
    };
    write(package, payload);
    write(checksums, good.toUpper() + '\n');
    assert(terrikon::matchesComponentChecksum(package, checksums, "tool", true));
    const QByteArray correct = good + " *tool\r\n";
    write(checksums, good + "  other\n" + correct);
    assert(terrikon::matchesComponentChecksum(package, checksums, "tool", false));
    assert(!terrikon::matchesComponentChecksum(package, checksums, "other-tool", false));
    write(checksums, correct + correct);
    assert(!terrikon::matchesComponentChecksum(package, checksums, "tool", false));
    write(checksums, correct);
    write(package, payload + '!');
    assert(!terrikon::matchesComponentChecksum(package, checksums, "tool", false));
}
