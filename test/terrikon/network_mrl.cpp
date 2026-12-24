/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "util/validators.hpp"
#include "util/network_mrl.hpp"
#include <QCoreApplication>
#include <cassert>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    UrlValidator validator(nullptr);
    const QStringList valid = {
        QStringLiteral("udp/ts://@:1234"),
        QStringLiteral("http/ts://example.invalid/stream?x=a%2Fb"),
        QStringLiteral("https/ts://example.invalid/video?x=1+2"),
    };
    for (QString input : valid)
    {
        int pos = 0;
        assert(validator.validate(input, pos) == QValidator::Acceptable);
        const auto fixed = terrikon::fixNetworkMrl(input);
        assert(fixed && *fixed == input);
        validator.fixup(input);
        assert(input == *fixed);
    }
    // The core's RFC URI helper alone destroys the forced demux separator.
    char *old = vlc_uri_fixup("udp/ts://@:1234");
    assert(old && QByteArray(old) == "udp/ts%3A//@%3A1234");
    free(old);
    QString ordinary = QStringLiteral("rtp://@:1234");
    int pos = 0;
    assert(validator.validate(ordinary, pos) == QValidator::Acceptable);
    assert(!terrikon::fixNetworkMrl(ordinary));
    QString invalid = QStringLiteral("http/ts://");
    assert(validator.validate(invalid, pos) != QValidator::Acceptable);
    assert(terrikon::fixNetworkMrl(invalid)->isEmpty());
    assert(!terrikon::fixNetworkMrl(QStringLiteral("http/unknown://example.invalid/a")));
    assert(!terrikon::fixNetworkMrl(QStringLiteral("file/ts:///tmp/track.ts")));
    assert(terrikon::fixNetworkMrl(QStringLiteral("http/ts://example.invalid/a\n"))->isEmpty());
    qInfo("Network TS MRL recognition and byte-preserving fixup: PASS");
}
