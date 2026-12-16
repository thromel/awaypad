// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "psncredentials.h"
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Credential check failed at line %d\n", __LINE__); return 1; } } while (0)

struct Profile
{
    int writes = 0;
    QString GetPsnRefreshToken() const { return "previous"; }
    QString GetTimeFormat() const { return "yyyyMMdd-hhmmss"; }
    void SetPsnAuthToken(const QString &) { ++writes; }
    void SetPsnRefreshToken(const QString &) { ++writes; }
    void SetPsnAuthTokenExpiry(const QString &) { ++writes; }
};

int main()
{
    using namespace PsnCredentials;
    Profile profile;
    const auto now = QDateTime::fromSecsSinceEpoch(1000);
    QJsonObject valid{{"access_token", "example"}, {"refresh_token", "next"}, {"expires_in", 90}};
    for (const auto &key : valid.keys()) {
        auto partial = valid;
        partial.remove(key);
        CHECK(!parse(partial, now).save(&profile, "previous", now));
    }
    for (const auto &bad : {"", "x\ny", " ", ".."}) {
        auto obj = valid;
        obj["access_token"] = bad;
        CHECK(!parse(obj, now).valid(now));
    }
    const auto pending = parse(valid, now);
    CHECK(pending.valid(now));
    CHECK(!pending.save(&profile, "obsolete", now));
    CHECK(!pending.save(&profile, "previous", now.addSecs(90)));
    CHECK(!pending.save(static_cast<Profile *>(nullptr), "previous", now));
    for (const auto &bad : {"", "0", "-12", "1a", "+4", " 5", "18446744073709551616"})
        CHECK(account({{"user_id", bad}}).isEmpty());
    CHECK(account({{"user_id", 42}}).isEmpty());
    CHECK(QByteArray::fromBase64(account({{"user_id", "258"}})).toHex() == "0201000000000000");
    CHECK(QByteArray::fromBase64(account({{"user_id", "18446744073709551615"}})) == QByteArray(8, char(255)));
    CHECK(!profile.writes);
    CHECK(pending.save(&profile, "previous", now));
    CHECK(profile.writes == 3);
    return 0;
}
