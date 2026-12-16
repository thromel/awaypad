// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once
#include <algorithm>
#include <QHostAddress>
#include <QRegularExpression>
#include <QUrlQuery>

namespace MacSetupValidation {
inline bool redirect(const QUrl &url, const QUrl &expected, const QString &nonce)
{
    const QUrlQuery query(url);
    const auto codes = query.allQueryItemValues("code", QUrl::FullyDecoded);
    const auto states = query.allQueryItemValues("state", QUrl::FullyDecoded);
    return url.isValid() && url.scheme() == "https" && !url.hasFragment()
        && url.adjusted(QUrl::RemoveQuery) == expected && !query.hasQueryItem("error")
        && !nonce.isEmpty() && states.size() == 1 && states.first() == nonce
        && codes.size() == 1 && !codes.first().trimmed().isEmpty() && codes.first().size() <= 2048;
}

inline bool digits(const QString &value, int size)
{
    return value.size() == size && std::all_of(value.begin(), value.end(), [](QChar c) {
        return c >= '0' && c <= '9';
    });
}

inline bool address(const QString &host)
{
    if (host.isEmpty() || host.size() > 253)
        return false;
    QHostAddress ip;
    if (ip.setAddress(host))
        return !ip.isMulticast() && !ip.isNull() && ip.scopeId().isEmpty();
    static const QRegularExpression label(QStringLiteral("\\A[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?\\z"));
    for (const auto &part : host.split('.'))
        if (!label.match(part).hasMatch())
            return false;
    return true;
}

inline bool account(const QString &value)
{
    const auto raw = value.toLatin1();
    auto decoded = QByteArray::fromBase64(raw, QByteArray::AbortOnBase64DecodingErrors);
    return decoded.size() == 8 && decoded.toBase64() == raw;
}

inline bool profile(const QString &name)
{
    static const QRegularExpression allowed(QStringLiteral("\\A[\\p{L}\\p{N} _-]{1,48}\\z"));
    return !name.isEmpty() && name == name.trimmed() && name.compare("default", Qt::CaseInsensitive)
        && name.compare("create new profile", Qt::CaseInsensitive) && allowed.match(name).hasMatch();
}
}
