// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "psnrecovery.h"
#include "../lib/src/remote/psndevices.h"
#include <cstdio>
#include <cstdlib>

static void check(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "PSN recovery failed: %s\n", what);
        std::exit(EXIT_FAILURE);
    }
}

int main()
{
    using namespace PsnRecovery;
    // Previous live wake completed the control path after 45.5 s and
    // delivered video another 18 s later. Neither should time out.
    check(connectTimeoutMs > 45500 && firstVideoTimeoutMs > 18000, "cold wake timing");
    check(connectTimeoutMs <= 90000 && firstVideoTimeoutMs <= 45000, "bounded connection");
    const auto now = QDateTime::fromSecsSinceEpoch(1000);
    check(authorization(true, true, true, now.addSecs(61), now) == Auth::UseToken, "fresh token");
    check(authorization(true, false, true, now.addSecs(61), now) == Auth::UseToken, "valid access only");
    check(authorization(true, true, true, now.addSecs(60), now) == Auth::Refresh, "expiry margin");
    check(authorization(false, true, true, {}, now) == Auth::Refresh, "missing access");
    check(authorization(true, false, true, {}, now) == Auth::SignIn, "no renewal");
    check(authorization(true, true, false, now.addSecs(90), now) == Auth::SignIn, "missing account");
    const auto denied = chiaki_psn_device_list_http_error(401);
    check(denied == CHIAKI_ERR_HTTP_UNAUTHORIZED && !retryTransport(denied), "401 requires fresh credentials");
    check(listAction(denied, false, true) == ListAction::Renew, "first 401 renews");
    check(listAction(denied, false, false) == ListAction::SignIn, "401 without refresh");
    check(listAction(denied, true, true) == ListAction::SignIn, "rejected replacement token");
    check(listAction(CHIAKI_ERR_SUCCESS, true, true) == ListAction::Publish, "renewed token succeeds");
    for (long status : {400, 403, 404, 429, 500, 502, 503}) {
        const auto error = chiaki_psn_device_list_http_error(status);
        check(error == CHIAKI_ERR_HTTP_NONOK && !retryTransport(error), "no blind HTTP retry");
        check(listAction(error, false, true) == ListAction::Publish, "only 401 renews");
    }
    for (int lifetime : {10, 3600}) {
        const auto auth = authorization(true, true, true, now.addSecs(lifetime), now);
        int renewals = auth == Auth::Refresh ? 1 : 0;
        for (int i = 0; i < 4 && listAction(denied, renewals != 0, true) == ListAction::Renew; ++i)
            ++renewals;
        check(renewals == 1, "expiry and rejection share one renewal budget");
    }
    check(retryTransport(CHIAKI_ERR_NETWORK) && retryTransport(CHIAKI_ERR_TIMEOUT), "bounded network retry");
    check(discovery(false, false, false, false, false) == Discovery::Ready, "PS4-only profile");
    check(discovery(true, true, true, true, false) == Discovery::Ready, "saved console matched");
    check(discovery(true, false, false, false, false) == Discovery::Empty, "no devices");
    check(discovery(true, false, true, false, false) == Discovery::Disabled, "remote play disabled");
    check(discovery(true, false, true, true, true) == Discovery::VerifyRename, "ask before rename");
    check(discovery(true, false, true, true, false) == Discovery::Mismatch, "ambiguous console");
    check(canRetry(true, true, false, true, true, true), "same console");
    check(!canRetry(false, true, false, true, true, true), "changed profile");
    check(!canRetry(true, false, false, true, true, true), "changed account");
    check(!canRetry(true, true, true, true, true, true), "no repeated registration");
    check(!canRetry(true, true, false, false, true, true), "missing device");
    check(!canRetry(true, true, false, true, true, false), "removed registration");
    Wake wake;
    check(!wake.begin(), "never auto-start");
    wake.start();
    check(wake.begin() && wake.retryable(), "initial attempt");
    wake.cancel();
    check(!wake.retryable() && !wake.begin(), "cancel wins over delayed callback");
    wake.start();
    for (int i = 0; i < Wake::maxAttempts; ++i)
        check(wake.begin(), "bounded retry");
    check(!wake.retryable() && !wake.begin(), "retry limit");
    return EXIT_SUCCESS;
}
