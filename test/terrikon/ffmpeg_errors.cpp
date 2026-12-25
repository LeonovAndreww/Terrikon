/* SPDX-License-Identifier: GPL-2.0-or-later */
/* ffmpeg's words in the log: useful, and without names from the computer. */
#undef NDEBUG
#include "terrikon/ffmpeg_errors.hpp"

#include <cassert>
#include <cstdio>

using terrikon::appendFfmpegErrors;
using terrikon::ffmpegErrorSummary;

int main()
{
    const QString input = QStringLiteral("C:/Users/fixtureUser/fixtureFolder/fixture movie.mkv");
    const QString output = QStringLiteral("C:/Users/fixtureUser/Videos/.terrikon-clip-AbCdEf");
    const auto summary = [&](const QByteArray &errors) { return ffmpegErrorSummary(errors, input, output); };

    // The whole path in any letter case, and the bare file name
    assert(summary("Error opening input file c:/users/fixtureuser/fixturefolder/Fixture Movie.mkv.\n")
           == QLatin1String("Error opening input file <input>."));
    assert(summary("fixture movie.mkv: Input/output error\n") == QLatin1String("<input>: Input/output error"));
#ifdef _WIN32 // Elsewhere a backslash separates nothing
    assert(summary("[in#0 @ 0001] Error opening input: Invalid data found when processing input\r\n"
                   "C:\\Users\\fixtureUser\\fixtureFolder\\fixture movie.mkv: Invalid data\r\n")
           == QLatin1String("[in#0 @ 0001] Error opening input: Invalid data found when processing input; <input>: Invalid data"));
    assert(summary("Error opening output C:\\Users\\fixtureUser\\Videos\\.terrikon-clip-AbCdEf\\clip.mp4: No space left on device\n")
           == QLatin1String("Error opening output <output>clip.mp4: No space left on device"));
#endif

    // The caller may also supply Windows separators even on Linux.
    QString nativeInput = input;
    nativeInput.replace(QLatin1Char('/'), QLatin1Char('\\'));
    QString nativeOutput = output;
    nativeOutput.replace(QLatin1Char('/'), QLatin1Char('\\'));
    assert(ffmpegErrorSummary(
               "C:/Users/fixtureUser/fixtureFolder/fixture movie.mkv: Invalid data\n"
               "fixture movie.mkv: Input/output error\n"
               "C:/Users/fixtureUser/Videos/.terrikon-clip-AbCdEf/clip.mp4: Conversion failed\n"
               "D:\\fixtureOther\\unknown.mkv: failed\n"
               "Encoder initialization failed\n", nativeInput, nativeOutput)
           == QLatin1String("<input>: Invalid data; <input>: Input/output error; "
                            "<output>clip.mp4: Conversion failed; Encoder initialization failed"));

    // Names nobody told about: other paths, other alphabets, quoted text
    assert(summary("D:\\fixtureOther\\a.mkv: failed\n/home/fixtureUser/a: failed\nhttps://fixture.invalid/a: failed\n").isEmpty());
    assert(summary("\xd0\xa4\xd0\xb8\xd0\xbb\xd1\x8c\xd0\xbc: failed\n").isEmpty());
    assert(summary("alias: 'fixture's name', volume: 'fixtureVolume' is missing\n")
           == QLatin1String("alias: '...' is missing"));
    assert(summary("Unknown title \"fixtureTitle\"\n") == QLatin1String("Unknown title '...'"));

    // Only the last lines, each of a limited length
    assert(summary("one\ntwo\nthree\nfour\nfive\n") == QLatin1String("two; three; four; five"));
    assert(summary(QByteArray(1000, 'x')).size() == 200);
    assert(summary({}).isEmpty() && ffmpegErrorSummary("a failure\n", {}, {}) == QLatin1String("a failure"));

    // A path cut in two at the start of the kept output is dropped whole
    QByteArray errors = "C:\\Users\\fixtureUser\\fixtureFolder\\fixture movie.mkv: failed\n";
    for (int i = 0; i < 100; ++i)
        appendFfmpegErrors(errors, "a line of output that says nothing about any file\n");
    assert(errors.size() <= 4096 && errors.startsWith("a line of"));
    errors = QByteArray(20, 'x') + "fixture movie.mkv: failed\n";
    appendFfmpegErrors(errors, QByteArray(4096 - 21, 'y') + '\n');
    assert(!errors.contains("movie") && errors.startsWith('y'));

    std::puts("ffmpeg errors: passed");
}
