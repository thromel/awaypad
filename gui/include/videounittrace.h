// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include <chiaki/ffmpegdecoder.h>
#include <QFile>
#include <QObject>
#include <QtConcurrent/QtConcurrentRun>
#include <vector>

// StreamSession joins the receiver before QObject destroys its children.
// Only the receiver touches the reserved storage between attach and join.
// No formatting, allocation or disk I/O occurs in the packet callback.
class VideoUnitTrace final : public QObject
{
public:
    static bool attach(QObject *session, ChiakiFfmpegDecoder *decoder, const QString &path)
    {
        auto *trace = new VideoUnitTrace(session, path);
        if (chiaki_ffmpeg_decoder_observe_video_units(decoder, record, trace))
            return true;
        delete trace;
        return false;
    }

    ~VideoUnitTrace() override
    {
        if (rows.empty())
            return;
        // The worker owns all data and does not depend on a running event loop.
        (void)QtConcurrent::run([file = path, data = std::move(rows)] {
            QFile out(file);
            if (!out.open(QIODevice::NewOnly | QIODevice::WriteOnly)) {
                qWarning("Cannot create video timing file.");
                return;
            }
            QByteArray chunk;
            for (const auto &r : data) {
                chunk += QByteArray::number(r.elapsed_us) + ',' + QByteArray::number(r.packet)
                      + ',' + QByteArray::number(r.frame) + ',' + QByteArray::number(r.unit)
                      + ',' + QByteArray::number(r.total) + ',' + QByteArray::number(r.fec) + '\n';
                if (chunk.size() >= 65536) {
                    if (out.write(chunk) != chunk.size()) {
                        qWarning("Cannot save video timing data.");
                        return;
                    }
                    chunk.clear();
                }
            }
            if (out.write(chunk) != chunk.size() || !out.flush())
                qWarning("Cannot finish video timing file.");
        });
    }

private:
    static constexpr size_t limit = 131072;
    VideoUnitTrace(QObject *session, const QString &path) : QObject(session), path(path)
    {
        rows.reserve(limit);
    }

    static bool record(const ChiakiVideoUnitTiming *unit, void *user)
    {
        if (unit->elapsed_us >= 60000000)
            return false;
        auto &rows = static_cast<VideoUnitTrace *>(user)->rows;
        rows.push_back(*unit);
        return rows.size() < limit;
    }

    QString path;
    std::vector<ChiakiVideoUnitTiming> rows;
};
