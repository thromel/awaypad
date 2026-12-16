// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <chiaki/session.h>
#include <QJsonObject>
#include <type_traits>

namespace MacPreferenceEdits {
// Tags used by the native menus. The Qt adapter verifies these against its enums.
inline constexpr int askOnDisconnect = 2;
inline constexpr int sleepOnSuspend = 1;

struct Resolution {
    int height;
    ChiakiVideoResolutionPreset preset;
};

inline constexpr Resolution resolutions[] = {
    {360, CHIAKI_VIDEO_RESOLUTION_PRESET_360p}, {540, CHIAKI_VIDEO_RESOLUTION_PRESET_540p},
    {720, CHIAKI_VIDEO_RESOLUTION_PRESET_720p}, {1080, CHIAKI_VIDEO_RESOLUTION_PRESET_1080p}
};

template<class Qml>
struct Flag {
    const char *key;
    bool (Qml::*read)() const;
    void (Qml::*write)(bool);
};

template<class Qml>
inline constexpr Flag<Qml> flags[] = {
    {"startMicUnmuted", &Qml::startMicUnmuted, &Qml::setStartMicUnmuted},
    {"backgroundController", &Qml::allowJoystickBackgroundEvents, &Qml::setAllowJoystickBackgroundEvents},
    {"keyboard", &Qml::keyboardEnabled, &Qml::setKeyboardEnabled},
    {"mouseTouch", &Qml::mouseTouchEnabled, &Qml::setMouseTouchEnabled},
    {"hideCursor", &Qml::hideCursor, &Qml::setHideCursor},
    {"showStats", &Qml::showStreamStats, &Qml::setShowStreamStats}
};

template<class Qml>
bool allowed(const QString &key, const QJsonValue &value, const QJsonObject &current)
{
    if (value.isBool()) {
        for (const auto &flag : flags<Qml>)
            if (key == flag.key)
                return true;
        return key == "prediction" || key == "diagnostics" ||
               (key == "nativeMetal" && current.value("metalAvailable").toBool());
    }
    // toInt rejects fractional and out-of-range JSON numbers.
    const int n = value.toInt(-1);
    if (n < 0)
        return false;
    if (key == "resolution") {
        for (const auto &resolution : resolutions)
            if (n == resolution.height)
                return true;
        return false;
    }
    if (key == "fps")
        return n == CHIAKI_VIDEO_FPS_PRESET_30 || n == CHIAKI_VIDEO_FPS_PRESET_60;
    if (key == "bitrate")
        return n == 0 || (n >= 2000 && n <= 100000);
    if (key == "codec")
        return n == CHIAKI_CODEC_H264 || n == CHIAKI_CODEC_H265 ||
               (n == CHIAKI_CODEC_H265_HDR && current.value("hdrAvailable").toBool());
    if (key == "volume")
        return n <= 128;
    if (key == "disconnectAction")
        return n <= askOnDisconnect;
    if (key == "suspendAction")
        return n <= sleepOnSuspend;
    return false;
}

// Both the app and the isolated tests use this dispatch. No setter is called
// until all values, their original values and the profile have been checked.
template<class Backend>
bool apply(Backend *backend, const QJsonObject &current, const QJsonObject &changes)
{
    const auto token = current.value("profileToken").toString();
    if (!backend || token.isEmpty() || changes.value("profileToken") != token)
        return false;

    using Qml = std::remove_pointer_t<decltype(backend->qmlSettings())>;
    const auto expected = changes.value("expected").toObject();
    if (expected.isEmpty() || expected.size() + 2 != changes.size())
        return false;
    for (auto it = expected.constBegin(); it != expected.constEnd(); ++it) {
        if (it.value() != current.value(it.key()) || !allowed<Qml>(it.key(), changes.value(it.key()), current))
            return false;
    }

    auto *settings = backend->macProfileSettings();
    auto *qml = backend->qmlSettings();
    const auto edited = [&](const QString &key) {
        return expected.contains(key) && current.value(key) != changes.value(key);
    };
    if (edited("resolution")) {
        for (const auto &resolution : resolutions) {
            if (resolution.height == changes.value("resolution").toInt())
                qml->setResolutionRemotePS5(resolution.preset);
        }
    }
    if (edited("fps"))
        qml->setFpsRemotePS5(changes.value("fps").toInt());
    if (edited("bitrate"))
        qml->setBitrateRemotePS5(changes.value("bitrate").toInt());
    if (edited("codec"))
        qml->setCodecRemotePS5(changes.value("codec").toInt());
    if (edited("volume"))
        qml->setAudioVolume(changes.value("volume").toInt());
    if (edited("disconnectAction"))
        qml->setDisconnectAction(changes.value("disconnectAction").toInt());
    if (edited("suspendAction"))
        qml->setSuspendAction(changes.value("suspendAction").toInt());
    for (const auto &flag : flags<Qml>) {
        if (edited(flag.key))
            (qml->*flag.write)(changes.value(flag.key).toBool());
    }
    if (edited("prediction"))
        settings->SetGapPredictionEnabled(changes.value("prediction").toBool());
    if (edited("diagnostics")) {
        const bool enabled = changes.value("diagnostics").toBool();
        settings->SetFrameDiagnosticsEnabled(enabled);
        if (!enabled)
            backend->clearInactiveFrameDiagnostics();
    }
    if (edited("nativeMetal"))
        backend->qmlWindow()->setNativeMetalEnabled(changes.value("nativeMetal").toBool());
    return true;
}
} // namespace MacPreferenceEdits
