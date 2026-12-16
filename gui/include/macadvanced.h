// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <QJsonArray>
#include <QJsonObject>

class QmlSettings;
QJsonArray macAdvancedFields(QmlSettings *qml);
bool applyMacAdvanced(QmlSettings *qml, const QJsonObject &edits, const QJsonObject &expected);
