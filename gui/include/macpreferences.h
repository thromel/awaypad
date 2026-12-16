// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <QJsonObject>

class QmlBackend;

// GUI thread only. Apply takes a sparse edit plus profileToken and expected values.
QJsonObject macPreferences(QmlBackend *backend);
bool applyMacPreferences(QmlBackend *backend, const QJsonObject &changes);
