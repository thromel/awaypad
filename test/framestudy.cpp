// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "framestudy.h"

#include <QCoreApplication>
#include <QThreadPool>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Frame study failed at line %d\n", __LINE__); return 1; } } while (0)

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir root;
    CHECK(root.isValid());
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
        for (int i = 0; i < 8 * 155; ++i)
            study.tick(now += 1000000, true, 18.5, 0, queue, true);
        CHECK(study.ready());
        study.tick(now += 1000000, true, 18.5, 0, queue, true);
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
    CHECK(rows.size() == 1407);
    CHECK(PresentationQueue(true, {}, true).predictionLeadMs() == 250);
    for (int i = 0; i <= 8; ++i) {
        const auto columns = rows.at(166 + i * 155).split(',');
        CHECK(columns.size() == 7 && columns[2].toInt() == i && columns[3].at(0) == modes.at(i));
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
