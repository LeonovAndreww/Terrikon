#include "../../modules/gui/qt/terrikon/waveform_peaks.hpp"

#include <QTemporaryDir>
#include <cassert>
#include <limits>

int main()
{
    QVector<float> bins;
    quint64 samples = 200;
    for (qsizetype i = 0; i < terrikon::waveformPeakLimit; ++i)
        terrikon::appendWaveformPeak(bins, i % 2 ? .75f : .25f, samples);
    assert(bins.size() == terrikon::waveformPeakLimit / 2);
    assert(bins.front() == .75f && bins.back() == .75f && samples == 400);

    QTemporaryDir dir;
    assert(dir.isValid());
    const QString path = terrikon::waveformCacheFile(dir.path(), 1);
    assert(terrikon::writeWaveformPeaks(path, bins));
    assert(terrikon::readWaveformPeaks(path) == bins);
    assert(terrikon::writeWaveformPeaks(path, {std::numeric_limits<float>::quiet_NaN()}));
    assert(terrikon::readWaveformPeaks(path).isEmpty());
    QFile truncated(path);
    assert(truncated.open(QIODevice::WriteOnly | QIODevice::Truncate));
    assert(truncated.write("x") == 1);
    truncated.close();
    assert(terrikon::readWaveformPeaks(path).isEmpty());
}
