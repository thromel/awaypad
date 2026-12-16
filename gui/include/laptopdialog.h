// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include <QDialog>
#include <memory>

class FrameDiagnostics;
class Settings;

// With null settings this is a disposable, offline preview. A real profile
// is changed only when the user chooses Save.
class LaptopDialog final : public QDialog
{
public:
    explicit LaptopDialog(Settings *settings, bool diagnosticsTab = false,
                          std::shared_ptr<FrameDiagnostics> diagnostics = {});
};
