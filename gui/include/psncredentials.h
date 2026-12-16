// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QtEndian>

namespace PsnCredentials
{
struct Tokens
{
    QString access, refresh;
    QDateTime expiry;

    bool valid(const QDateTime &now) const
    {
        return expiry.isValid() && expiry > now && !access.isEmpty() && !refresh.isEmpty();
    }

    template<class Profile>
    bool save(Profile *profile, const QString &expectedRefresh, const QDateTime &now) const
    {
        if (!profile || !valid(now) || profile->GetPsnRefreshToken() != expectedRefresh)
            return false;
        profile->SetPsnAuthToken(access);
        profile->SetPsnRefreshToken(refresh);
        profile->SetPsnAuthTokenExpiry(expiry.toString(profile->GetTimeFormat()));
        return true;
    }
};

inline Tokens parse(const QJsonObject &object, const QDateTime &now)
{
    const auto access = object.value("access_token").toString();
    const auto refresh = object.value("refresh_token").toString();
    for (const auto &token : {access, refresh})
        for (QChar c : token)
            if (c.unicode() < 0x21 || c.unicode() > 0x7e)
                return {};
    const int seconds = object.value("expires_in").toInt();
    if (seconds <= 0 || access == "." || access == "..")
        return {};
    return {access, refresh, now.addSecs(seconds)};
}

// PSN supplies the ID as a decimal string. Converting via JSON double would
// silently round large IDs. Reject partial parses and overflow.
inline QByteArray account(const QJsonObject &object)
{
    const QString decimal = object.value("user_id").toString();
    if (decimal.isEmpty() || decimal.size() > 20)
        return {};
    for (QChar c : decimal)
        if (c < '0' || c > '9')
            return {};
    bool ok = false;
    const quint64 id = decimal.toULongLong(&ok);
    if (!ok || !id)
        return {};
    QByteArray bytes(sizeof(id), Qt::Uninitialized);
    qToLittleEndian(id, bytes.data());
    return bytes.toBase64();
}
}
