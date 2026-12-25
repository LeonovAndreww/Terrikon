// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include "terrikon/setup_choices.hpp"
#include <cassert>

int main(int argc, char **argv)
{
    using namespace terrikon;
    QCoreApplication app(argc, argv);
#ifdef _WIN32
    if (argc > 1)
    {
        const auto name = QStringLiteral("InstallComponents");
        assert(!setupChoice(name).isValid());
        QSettings machine = setupRegistry();
        machine.setValue(name, QStringLiteral("yt-dlp"));
        machine.setValue(QStringLiteral("InstallDir"), QStringLiteral("C:\\windows"));
        machine.sync();
        assert(!setupChoice(name).isValid()); // another copy is installed
        machine.setValue(QStringLiteral("InstallDir"),
                         QDir::toNativeSeparators(app.applicationDirPath()));
        machine.sync();
        assert(requestedTools(setupChoice(name)) == QStringList("yt-dlp"));
        assert(!setupUpdateCheck());
        for (const bool on : { false, true })
        {
            machine.setValue(QStringLiteral("UpdateCheck"), QString::number(on));
            machine.sync();
            assert(setupUpdateCheck() == on);
        }
    }
#endif
    const QStringList both{ "ffmpeg", "yt-dlp" };
    // Written by the setups up to terrikon.7
    assert(requestedTools(QStringLiteral("1")) == both);
    assert(requestedTools(1) == both);
    assert(requestedTools(QStringLiteral("0")).isEmpty());
    assert(requestedTools({}).isEmpty());

    assert(requestedTools(QStringLiteral("ffmpeg")) == QStringList("ffmpeg"));
    assert(requestedTools(QStringLiteral("yt-dlp")) == QStringList("yt-dlp"));
    assert(requestedTools(QStringLiteral("other")).isEmpty());

    // current value, previous default, choice of the setup
    assert(takesSetupDefault(true, true, false)); // first start after setup
    assert(!takesSetupDefault(false, true, true)); // turned off in the player
    assert(!takesSetupDefault(true, false, false)); // turned on in the player
    assert(takesSetupDefault(false, false, true)); // chosen anew in setup
    assert(!takesSetupDefault(true, true, true));
}
