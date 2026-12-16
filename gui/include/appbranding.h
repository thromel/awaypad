// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include <QString>

namespace AppBranding
{
// Display only. Qt's organization and application names identify the existing
// preferences and registration stores, including per-profile settings.
#ifdef Q_OS_MACOS
inline constexpr char name[] = "AwayPad";
#else
inline constexpr char name[] = "chiaki-ng";
#endif

inline QString displayName(const QString &profile = {})
{
    const QString title = QString::fromLatin1(name);
    if (profile.isEmpty())
        return title;
#ifdef Q_OS_MACOS
    return title + QStringLiteral(" · ") + profile;
#else
    return title + ':' + profile;
#endif
}
}
