// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "framestudy.h"
#include "videounittrace.h"
#include "../lib/src/videotiming.h"

#include <QCoreApplication>
#include <QThreadPool>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Frame study failed at line %d\n", __LINE__); return 1; } } while (0)

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir root;
    CHECK(root.isValid());
    // Exercise the complete timed-decoder observer and the post-join writer.
    const auto path = root.filePath("units.csv");
    {
        QObject owner;
        ChiakiSession session = {};
        ChiakiFfmpegDecoder decoder = {};
        CHECK(chiaki_ffmpeg_decoder_init(&decoder, nullptr, CHIAKI_CODEC_H264, 60,
                                        nullptr, nullptr, nullptr, nullptr) == CHIAKI_ERR_SUCCESS);
        CHECK(!VideoUnitTrace::attach(&owner, &decoder, path));
        CHECK(chiaki_ffmpeg_decoder_attach_timed(&decoder, &session));
        CHECK(VideoUnitTrace::attach(&owner, &decoder, path));
        CHECK(!VideoUnitTrace::attach(&owner, &decoder, path));
        auto *sink = static_cast<ChiakiTimedVideoSink *>(session.video_sample_cb_user);
        ChiakiTakionAVPacket packet = {};
        packet.is_video = true;
        packet.packet_index = 65534;
        packet.frame_index = 65535;
        packet.units_in_frame_total = 3;
        packet.units_in_frame_fec = 1;
        for (int i : {0, 2, 1, 3, 4, 5}) {
            packet.packet_index = uint16_t(65534 + i);
            packet.frame_index = uint16_t(65535 + i / 3);
            packet.unit_index = i % 3;
            chiaki_media_trace_record(&sink->media, &packet, 999999 + (i < 3 ? 0 : 16000), 0);
        }
        chiaki_media_trace_record(&sink->media, &packet, 60999999, 0);
        CHECK(!sink->media.unit_cb);
        CHECK(!QFile::exists(path));
        chiaki_ffmpeg_decoder_fini(&decoder);
    }
    QThreadPool::globalInstance()->waitForDone();
    QFile units(path);
    CHECK(units.open(QIODevice::ReadOnly));
    CHECK(units.readAll() == "0,0,0,0,3,1\n0,2,0,2,3,1\n0,1,0,1,3,1\n"
                             "16000,3,1,0,3,1\n16000,4,1,1,3,1\n16000,5,1,2,3,1\n");
    const qint64 start = 990123456;
    auto trace = std::make_shared<FrameDiagnostics>();
    PresentationQueue queue(true, trace);
    {
        FrameStudy study(root.path(), trace, start, true);
        CHECK(study.ready());
        auto ticket = trace->begin({}, start + 25, start + 42);
        ticket.submitted(start + 45);
        ticket.presented(start + 100);
        // Hidden windows and time asleep must not advance a block.
        qint64 now = start + 200000000;
        for (int i = 0; i < 165; ++i)
            study.tick(now += 1000000, false, 0, 0, queue, true);
        const auto tick = [&](bool displayed) {
            auto sample = trace->begin({}, now + 100, now + 200);
            sample.submitted(now + 300);
            sample.presented(displayed ? now + 400 : 0);
            study.tick(now += 1000000, true, 18.5, 0, queue, true);
        };
        for (int i = 0; i < 180; ++i)
            tick(false);
        CHECK(trace->snapshot().summary.skipped == 180);
        for (int i = 0; i < 8 * 155; ++i)
            tick(true);
        CHECK(study.ready());
        tick(true);
        CHECK(!study.ready());
    }
    QThreadPool::globalInstance()->waitForDone();
    auto folders = QDir(root.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    CHECK(folders.size() == 1);
    QDir folder(root.filePath(folders.first()));
    QFile windows(folder.filePath("windows.csv"));
    CHECK(windows.open(QIODevice::ReadOnly));
    const auto rows = windows.readAll().trimmed().split('\n');
    const QByteArray modes = "100101101";
    CHECK(rows.size() == 1407 + 180);
    for (int i = 166; i < 166 + 180; ++i) {
        const auto columns = rows.at(i).split(',');
        CHECK(columns.size() == 8 && columns[1] == "1" && columns[2] == "0" && columns.last() == "0");
    }
    CHECK(PresentationQueue(true, {}, true).predictionLeadMs() == 250);
    for (int i = 0; i <= 8; ++i) {
        const auto columns = rows.at(166 + 180 + i * 155).split(',');
        CHECK(columns.size() == 8 && columns.last() == "1" && columns[2].toInt() == i && columns[3].at(0) == modes.at(i));
        CHECK(columns[6].toInt() == (modes.at(i) == '1' ? 950 : 0));
    }
    auto parts = folder.entryList({"frames-*.csv"}, QDir::Files);
    CHECK(!parts.isEmpty());
    QFile file(folder.filePath(parts.last()));
    CHECK(file.open(QIODevice::ReadOnly));
    const auto csv = file.readAll();
    CHECK(!csv.contains(QByteArray::number(start)) && csv.contains(",25,,42,45,,100,"));
    return 0;
}
