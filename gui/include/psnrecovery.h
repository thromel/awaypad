// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include <chiaki/common.h>
#include <QDateTime>

namespace PsnRecovery
{
// A cold PS5 can spend over 45 seconds just opening the control path.
// Give the data path its own budget once the console has answered.
constexpr int connectTimeoutMs = 90000;
constexpr int firstVideoTimeoutMs = 45000;

enum class Auth { SignIn, Refresh, UseToken };
enum class Discovery { Ready, Empty, Disabled, VerifyRename, Mismatch };
enum class ListAction { Publish, Renew, SignIn };

inline ListAction listAction(ChiakiErrorCode error, bool alreadyRenewed, bool canRenew)
{
    if (error != CHIAKI_ERR_HTTP_UNAUTHORIZED)
        return ListAction::Publish;
    return canRenew && !alreadyRenewed ? ListAction::Renew : ListAction::SignIn;
}

inline bool retryTransport(ChiakiErrorCode error)
{
    return error == CHIAKI_ERR_NETWORK || error == CHIAKI_ERR_TIMEOUT;
}

inline Discovery discovery(bool registered, bool matched, bool devices, bool enabled, bool renameCandidate)
{
    if (!registered || matched)
        return Discovery::Ready;
    if (!devices)
        return Discovery::Empty;
    if (!enabled)
        return Discovery::Disabled;
    return renameCandidate ? Discovery::VerifyRename : Discovery::Mismatch;
}

inline Auth authorization(bool token, bool refresh, bool account, const QDateTime &expiry, const QDateTime &now)
{
    if (!account)
        return Auth::SignIn;
    if (token && expiry.isValid() && expiry > now.addSecs(60))
        return Auth::UseToken;
    return refresh ? Auth::Refresh : Auth::SignIn;
}

// A retry must still target the registered console and the same signed-in
// profile. Never replay an automatic registration or substitute a new device.
inline bool canRetry(bool sameProfile, bool sameAccount, bool registration, bool hasDevice,
                     bool ps5, bool stillRegistered)
{
    return sameProfile && sameAccount && !registration && hasDevice && (!ps5 || stillRegistered);
}

struct Wake
{
    static constexpr int maxAttempts = 3;
    int attempts = 0;
    bool active = false;
    bool waitingForStop = false;

    // Wake notification and the preceding session's quit callback may arrive
    // in either order. Only arm the first attempt after both have arrived.
    bool start(bool stopping = false)
    {
        attempts = 0;
        active = true;
        waitingForStop = stopping;
        return !waitingForStop;
    }
    bool stopped()
    {
        if (!active || !waitingForStop)
            return false;
        waitingForStop = false;
        return true;
    }
    void cancel() { active = false; waitingForStop = false; }
    bool begin()
    {
        if (!active || waitingForStop || attempts >= maxAttempts)
            return false;
        ++attempts;
        return true;
    }
    bool retryable() const { return active && !waitingForStop && attempts < maxAttempts; }
};
}
