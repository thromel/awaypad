// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include <QByteArray>
#include <QByteArrayView>

#include <cstring>

// Byte FIFO for decoded PCM. The caller serializes access. No borrowed
// storage survives push() or take(), so device I/O can run outside the lock.
class AudioOutputRing
{
public:
    qsizetype capacity() const { return storage.size(); }
    qsizetype size() const { return used; }
    bool empty() const { return used == 0; }

    void reset(qsizetype newCapacity)
    {
        storage.clear();
        if (newCapacity > 0)
            storage.resize(newCapacity);
        clear();
    }

    void clear()
    {
        head = 0;
        used = 0;
    }

    // Keep the newest bytes. Return how many bytes were discarded.
    qsizetype push(QByteArrayView input)
    {
        const qsizetype limit = capacity();
        if (!limit || input.isEmpty())
            return input.size();

        const qsizetype available = limit - used;
        const qsizetype dropped = qMax<qsizetype>(0, input.size() - available);
        if (input.size() >= limit) {
            std::memcpy(storage.data(), input.data() + (input.size() - limit), limit);
            head = 0;
            used = limit;
            return dropped;
        }

        if (dropped) {
            head = (head + dropped) % limit;
            used -= dropped;
        }

        const qsizetype tail = (head + used) % limit;
        const qsizetype first = qMin(input.size(), limit - tail);
        std::memcpy(storage.data() + tail, input.data(), first);
        if (first < input.size())
            std::memcpy(storage.data(), input.data() + first, input.size() - first);
        used += input.size();
        return dropped;
    }

    // A wrapped read is deliberately split across two drain iterations.
    qsizetype take(QByteArray &chunk, qsizetype maxBytes)
    {
        if (empty() || maxBytes <= 0) {
            chunk.resize(0);
            return 0;
        }

        const qsizetype count = qMin(used, qMin(maxBytes, capacity() - head));
        chunk.resize(count);
        std::memcpy(chunk.data(), storage.constData() + head, count);
        head = (head + count) % capacity();
        used -= count;
        return count;
    }

private:
    QByteArray storage;
    qsizetype head = 0;
    qsizetype used = 0;
};
