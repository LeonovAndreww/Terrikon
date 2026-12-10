#include "../../modules/gui/qt/terrikon/clip_packets.hpp"

#include <QFile>
#include <cassert>

int main(int argc, char **argv)
{
    terrikon::ClipPackets packets(20.);
    packets.add("packet|codec_type=audio|stream_index=7|pts_time=12.0|size=4\n"
                 "packet|codec_type=video|stream_index=6|pts_time=19.0|");
    packets.add("size=100\npacket|codec_type=video|stream_index=6|pts_time=21|size=129\n"
                "packet|codec_type=video|stream_index=0|pts_time=0|size=50\n"
                "stream|index=0|codec_type=video|disposition:attached_pic=1\n"
                "stream|index=7|codec_type=audio\nstream|index=2|codec_type=audio\n"
                "stream|index=6|codec_type=video|disposition:attached_pic=0");
    assert(packets.bytes({0}, 1) == 100.);
    assert(packets.bytes({1}, 1) == 104.);
    assert(packets.bytes({}, -1) == 104.);

    terrikon::ClipPackets invalid(20.);
    invalid.add(QByteArray(4097, 'a'));
    invalid.add("\nstream|index=0|codec_type=video\n");
    assert(invalid.bytes({}, -1) < 0.);

    if (argc == 2)
    {
        QFile report(QString::fromLocal8Bit(argv[1]));
        assert(report.open(QIODevice::ReadOnly));
        terrikon::ClipPackets recorded(2.);
        while (!report.atEnd())
            recorded.add(report.read(51));
        assert(recorded.bytes({0}, 1) > recorded.bytes({}, 0));
        assert(recorded.bytes({1}, 1) == recorded.bytes({}, 0)); // later audio had no packets
    }
}
