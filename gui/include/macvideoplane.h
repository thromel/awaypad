// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#pragma once

#include "framediagnostics.h"

#include <functional>
#include <memory>

struct AVFrame;

// Main-thread interface. The native view and the event loop belong to Qt.
class MacVideoPlane
{
public:
    MacVideoPlane(void *nativeView, std::function<void()> onFailure);
    ~MacVideoPlane();
    MacVideoPlane(const MacVideoPlane &) = delete;
    MacVideoPlane &operator=(const MacVideoPlane &) = delete;

    static bool supports(const AVFrame *frame);
    bool valid() const;
    bool visible() const;
    bool submit(const AVFrame *frame, int mode, float zoom, bool highQuality, bool vsync,
                bool *dropped = nullptr, FrameDiagnostics::Ticket ticket = {});
    void hide();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
