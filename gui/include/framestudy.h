// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include "presentationqueue.h"
#include <QDir>
#include <QFile>
#include <QFuture>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>

// An explicit developer opt-in, independent of the user's export button.
// One relative clock lets an offline reader merge overlapping snapshots.
// No raw media, console identifiers, wall clock dates or input events.
class FrameStudy
{
public:
    static constexpr qint64 blockUs = 155000000;
    static constexpr int blocks = 8;

    FrameStudy(const QString &root, std::shared_ptr<FrameDiagnostics> trace, qint64 now, bool compare)
        : directory(QDir(root).filePath("chiaki-XXXXXX")), trace(std::move(trace)), origin(now),
          lastTick(now), lastWrite(now), compare(compare)
    {
        if (!directory.isValid())
            return;
        stats.setFileName(directory.filePath("windows.csv"));
        if (!stats.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return;
        directory.setAutoRemove(false);
        stats.write("elapsed_us,visible,block,prediction,video_mbps,loss,lead_ms,display_progress\n");
    }

    ~FrameStudy()
    {
        if (stats.isOpen() && !finished) {
            work.waitForFinished();
            writeSnapshot();
        }
    }

    bool ready() const { return stats.isOpen() && !finished; }

    QString unitTracePath() const { return directory.filePath("video-units.csv"); }

    static bool predict(int index)
    {
        // AB, BA, BA, AB. End in the user's original enabled mode.
        return index == 0 || index == 3 || index == 5 || index == 6 || index >= blocks;
    }

    void tick(qint64 now, bool visible, double mbps, double loss, PresentationQueue &queue, bool original)
    {
        if (!ready())
            return;
        const qint64 delta = now - lastTick;
        // Qt can still report an exposed window while the display is locked.
        const auto display = trace->latestPresentationUs();
        const bool progress = visible && display > uint64_t(lastTick) && display <= uint64_t(now);
        if (progress && hadProgress && delta > 0 && delta < 2000000)
            active += delta;
        lastTick = now;
        hadProgress = progress;
        const bool timeout = now - origin >= 1800000000;
        if (compare && (timeout || active >= blockUs)) {
            const int next = timeout ? blocks : block + 1;
            if (queue.setPredictionWhenIdle(predict(next))) {
                active = 0;
                block = next;
            }
        }
        const bool enabled = compare ? predict(block) : original;
        const QByteArray row = QByteArray::number(now - origin) + ',' + QByteArray::number(int(visible))
            + ',' + QByteArray::number(block) + ',' + QByteArray::number(int(enabled))
            + ',' + QByteArray::number(mbps) + ',' + QByteArray::number(loss) + ','
            + QByteArray::number(enabled ? queue.predictionLeadMs() : 0) + ','
            + QByteArray::number(int(progress)) + '\n';
        if (stats.write(row) != row.size() || !stats.flush())
            qWarning("Frame study could not save a timing sample.");
        finished = block >= blocks || (timeout && !compare);
        if (finished || (now - lastWrite >= 45000000 && work.isFinished())) {
            lastWrite = now;
            writeSnapshot();
        }
    }

private:
    void writeSnapshot()
    {
        const auto file = directory.filePath(QString("frames-%1.csv").arg(++part, 3, 10, QChar('0')));
        // Workers own their inputs. No window, session or queue crosses threads.
        work = QtConcurrent::run([file, samples = trace, start = origin] {
            const auto csv = samples->snapshot().csv(start);
            QFile output(file);
            if (!output.open(QIODevice::NewOnly | QIODevice::WriteOnly)
                    || output.write(csv.data(), qint64(csv.size())) != qint64(csv.size()) || !output.flush())
                qWarning("Frame study could not save a timing window.");
        });
    }

    QTemporaryDir directory;
    QFile stats;
    QFuture<void> work;
    std::shared_ptr<FrameDiagnostics> trace;
    qint64 origin, lastTick, lastWrite, active = 0;
    int block = 0, part = 0;
    bool compare, hadProgress = false, finished = false;
};
