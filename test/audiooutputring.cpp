// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "audiooutputring.h"

#include <cstdio>
#include <cstdlib>
#include <random>

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "Audio output ring failed at line %d: %s\n", __LINE__, #expr); \
    return EXIT_FAILURE; \
} } while (false)

int main()
{
    AudioOutputRing ring;
    QByteArray chunk("stale");
    CHECK(ring.push("ignored") == 7);
    CHECK(ring.empty() && ring.take(chunk, 8) == 0 && chunk.isEmpty());

    // The callback's input can be overwritten as soon as push returns.
    ring.reset(8);
    QByteArray source("abcdef");
    CHECK(ring.push(source) == 0);
    source.fill('x');
    CHECK(ring.take(chunk, 0) == 0 && ring.size() == 6);
    CHECK(ring.take(chunk, 4) == 4 && chunk == "abcd");
    CHECK(ring.push("ghijk") == 0);
    CHECK(chunk == "abcd");
    CHECK(ring.take(chunk, 8) == 4 && chunk == "efgh");
    CHECK(ring.take(chunk, 8) == 3 && chunk == "ijk");

    ring.clear();
    CHECK(ring.push("abcdef") == 0);
    CHECK(ring.push("ghij") == 2);
    CHECK(ring.take(chunk, 8) == 6 && chunk == "cdefgh");
    CHECK(ring.push("0123456789") == 4);
    CHECK(ring.take(chunk, 8) == 8 && chunk == "23456789");
    CHECK(ring.push("abc") == 0);
    ring.clear();
    CHECK(ring.empty() && ring.capacity() == 8);
    CHECK(ring.push("abc") == 0);
    ring.reset(4);
    CHECK(ring.empty() && ring.capacity() == 4);
    CHECK(ring.take(chunk, 4) == 0 && chunk.isEmpty());

    // Compare wrap, partial reads and dropped prefixes to a simple linear FIFO.
    std::mt19937 random(42);
    for (int capacity : {0, 1, 7, 16, 97}) {
        ring.reset(capacity);
        QByteArray fifo;
        for (int i = 0; i < 4000; ++i) {
            const int count = static_cast<int>(random() % (capacity + 8));
            if (random() & 1) {
                QByteArray input(count, 0);
                for (char &byte : input)
                    byte = static_cast<char>(random() & 255);
                fifo.append(input);
                const qsizetype dropped = qMax<qsizetype>(0, fifo.size() - capacity);
                CHECK(ring.push(input) == dropped);
                fifo.remove(0, dropped);
            } else {
                const qsizetype n = ring.take(chunk, count);
                CHECK(n >= 0 && n <= count && n <= fifo.size());
                CHECK((n == 0) == (count == 0 || fifo.isEmpty()));
                CHECK(chunk == fifo.left(n));
                fifo.remove(0, n);
            }
            CHECK(ring.size() == fifo.size() && ring.empty() == fifo.isEmpty());
        }
    }
    return EXIT_SUCCESS;
}
