// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include "macsetupvalidation.h"
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "Form validation failed at line %d\n", __LINE__); return 1; } } while (0)

int main()
{
    using namespace MacSetupValidation;
    const QUrl expected("https://example.invalid/callback");
    const QString query = "?code=example&state=sample";
    auto valid = [&](const QString &url) { return redirect(QUrl(url, QUrl::StrictMode), expected, "sample"); };
    CHECK(valid(expected.toString() + query));
    CHECK(!valid(expected.toString() + "-other" + query));
    CHECK(!valid(expected.toString() + query + "&state=sample"));
    CHECK(!valid(expected.toString() + query + "&code=other"));
    CHECK(!valid(expected.toString() + query + "&error=denied"));
    CHECK(!valid(expected.toString() + query + "#ignored"));
    CHECK(!valid(expected.toString() + "?code=example"));
    CHECK(!valid(expected.toString() + "?code=&state=sample"));
    CHECK(!valid(expected.toString() + "?code=example&state=old"));
    CHECK(!valid("http://example.invalid/callback" + query));
    CHECK(!valid("https://example.invalid.other/callback" + query));
    CHECK(!valid("https://name@example.invalid/callback" + query));
    CHECK(!valid("https://example.invalid:5000/callback" + query));
    CHECK(digits("0001", 4) && digits("00123456", 8));
    CHECK(!digits("123", 4) && !digits("1234 ", 4) && !digits("１２３４", 4));
    CHECK(address("studio.local") && address("192.0.2.1") && address("2001:db8::2"));
    CHECK(!address("https://example.invalid") && !address("example.invalid:443") && !address(""));
    CHECK(account(QByteArray(8, 'a').toBase64()));
    CHECK(!account(QByteArray(7, 'a').toBase64()) && !account("invalid"));
    CHECK(profile("Guest 2") && !profile("../Guest") && !profile("DEFAULT") && !profile(" "));
    return 0;
}
