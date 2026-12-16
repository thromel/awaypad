// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "macpreferences.h"
#include "macpreferenceedits.h"
#include "qmlbackend.h"

#include <QThread>
#include <QUuid>

namespace {
static_assert(int(DisconnectAction::AlwaysNothing) == 0 && int(DisconnectAction::AlwaysSleep) == 1 &&
              int(DisconnectAction::Ask) == MacPreferenceEdits::askOnDisconnect);
static_assert(int(SuspendAction::Nothing) == 0 && int(SuspendAction::Sleep) == MacPreferenceEdits::sleepOnSuspend);

// A profile switch replaces the Settings object. Keep this nonce in memory only.
QString profileToken(Settings *settings)
{
    constexpr auto key = "_awayPadPreferencesNonce";
    auto token = settings->property(key).toString();
    if (token.isEmpty()) {
        token = QUuid::createUuid().toString(QUuid::WithoutBraces);
        settings->setProperty(key, token);
    }
    return token;
}
}

QJsonObject macPreferences(QmlBackend *backend)
{
    if (!backend || backend->thread() != QThread::currentThread())
        return {};
    auto *settings = backend->macProfileSettings();
    auto *qml = backend->qmlSettings();
    auto *window = backend->qmlWindow();
    if (!settings || !qml || !window)
        return {};

    QJsonObject rates;
    int height = 0;
    const auto selected = settings->GetResolutionRemotePS5();
    for (const auto &resolution : MacPreferenceEdits::resolutions) {
        ChiakiConnectVideoProfile profile = {};
        chiaki_connect_video_profile_preset(&profile, resolution.preset, CHIAKI_VIDEO_FPS_PRESET_60);
        rates.insert(QString::number(resolution.height), int(profile.bitrate));
        if (resolution.preset == selected)
            height = resolution.height;
    }
    QJsonObject values {
        {"profileToken", profileToken(settings)},
        {"resolution", height},
        {"autoRates", rates},
        {"fps", qml->fpsRemotePS5()},
        {"bitrate", qml->bitrateRemotePS5()},
        {"codec", qml->codecRemotePS5()},
        {"hdrAvailable", settings->GetRenderBackend() != RenderBackend::OpenGL},
        {"volume", qml->audioVolume()},
        {"disconnectAction", qml->disconnectAction()},
        {"suspendAction", qml->suspendAction()},
        {"laptopProfile", settings->GetLaptopProfile()},
        {"prediction", settings->GetGapPredictionEnabled()},
        {"diagnostics", settings->GetFrameDiagnosticsEnabled()},
        {"directMapping", settings->GetDirectFrameMapping()},
        {"nativeMetal", window->nativeMetalEnabled()},
        {"metalAvailable", window->runtimeRendererBackend() == int(RenderBackend::Vulkan)},
        {"metalActive", window->metalVideoVisible()}
    };
    for (const auto &flag : MacPreferenceEdits::flags<QmlSettings>)
        values.insert(flag.key, (qml->*flag.read)());
    return values;
}

bool applyMacPreferences(QmlBackend *backend, const QJsonObject &changes)
{
    return MacPreferenceEdits::apply(backend, macPreferences(backend), changes);
}
