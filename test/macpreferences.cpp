// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "macpreferenceedits.h"

#include <QJsonArray>
#include <cstdio>
#include <cstdlib>

namespace {
// No application, QSettings instance, controller, audio device or session.
struct Recorder {
    QJsonObject writes;
    int calls = 0;
    int clears = 0;

    Recorder *macProfileSettings() { return this; }
    Recorder *qmlSettings() { return this; }
    Recorder *qmlWindow() { return this; }

    void save(const char *key, QJsonValue value) { ++calls; writes.insert(key, value); }
    void setResolutionRemotePS5(int n) { save("resolution", n); }
    void setFpsRemotePS5(int n) { save("fps", n); }
    void setBitrateRemotePS5(int n) { save("bitrate", n); }
    void setCodecRemotePS5(int n) { save("codec", n); }
    void setAudioVolume(int n) { save("volume", n); }
    void setDisconnectAction(int n) { save("disconnectAction", n); }
    void setSuspendAction(int n) { save("suspendAction", n); }
    void setStartMicUnmuted(bool v) { save("startMicUnmuted", v); }
    void setAllowJoystickBackgroundEvents(bool v) { save("backgroundController", v); }
    void setKeyboardEnabled(bool v) { save("keyboard", v); }
    void setMouseTouchEnabled(bool v) { save("mouseTouch", v); }
    void setHideCursor(bool v) { save("hideCursor", v); }
    void setShowStreamStats(bool v) { save("showStats", v); }
    void SetGapPredictionEnabled(bool v) { save("prediction", v); }
    void SetFrameDiagnosticsEnabled(bool v) { save("diagnostics", v); }
    void setNativeMetalEnabled(bool v) { save("nativeMetal", v); }
    void clearInactiveFrameDiagnostics() { ++clears; }

    bool startMicUnmuted() const { return false; }
    bool allowJoystickBackgroundEvents() const { return false; }
    bool keyboardEnabled() const { return true; }
    bool mouseTouchEnabled() const { return true; }
    bool hideCursor() const { return true; }
    bool showStreamStats() const { return false; }
};

QJsonObject baseline()
{
    Recorder defaults;
    QJsonObject values{
        {"profileToken", "profile-a"}, {"resolution", 1080}, {"fps", 60},
        {"codec", 1}, {"bitrate", 20000}, {"volume", 90}, {"disconnectAction", 2},
        {"suspendAction", 0}, {"prediction", true}, {"diagnostics", true},
        {"nativeMetal", true}, {"metalAvailable", true}, {"hdrAvailable", true},
        {"metalActive", false}, {"directMapping", true}, {"laptopProfile", 1}
    };
    for (const auto &flag : MacPreferenceEdits::flags<Recorder>)
        values.insert(flag.key, (defaults.*flag.read)());
    return values;
}

QJsonObject request(QJsonObject fields)
{
    const auto initial = baseline();
    QJsonObject expected;
    for (auto it = fields.constBegin(); it != fields.constEnd(); ++it)
        expected.insert(it.key(), initial.value(it.key()));
    fields.insert("profileToken", initial.value("profileToken"));
    fields.insert("expected", expected);
    return fields;
}

int checked = 0;
void check(const char *label, const QJsonObject &payload, bool accepted,
           const QJsonObject &writes = {}, const QJsonObject &current = baseline())
{
    Recorder recorder;
    const auto result = MacPreferenceEdits::apply(&recorder, current, payload);
    if (result != accepted || recorder.writes != writes || recorder.calls != writes.size() ||
        recorder.clears != int(writes.value("diagnostics") == QJsonValue(false))) {
        std::fprintf(stderr, "Unexpected macOS preference routing for %s\n", label);
        std::exit(EXIT_FAILURE);
    }
    ++checked;
}
}

int main()
{
    const auto edit = request({{"volume", 0}, {"prediction", false}});
    check("sparse zero and false", edit, true, {{"volume", 0}, {"prediction", false}});
    check("resolution keeps bitrate", request({{"resolution", 720}}), true,
          {{"resolution", CHIAKI_VIDEO_RESOLUTION_PRESET_720p}});
    check("no-op", request({{"bitrate", 20000}, {"diagnostics", true}}), true);
    check("switch to Auto", request({{"bitrate", 0}}), true, {{"bitrate", 0}});
    for (int n : {2000, 15555, 100000})
        check("custom bitrate", request({{"bitrate", n}}), true, {{"bitrate", n}});
    const QJsonObject fields{
        {"volume", 128}, {"fps", 30}, {"codec", 2}, {"disconnectAction", 0},
        {"suspendAction", 1}, {"showStats", true}, {"startMicUnmuted", true},
        {"backgroundController", true}, {"keyboard", false}, {"mouseTouch", false},
        {"hideCursor", false}, {"prediction", false}, {"diagnostics", false}, {"nativeMetal", false}
    };
    check("explicit changes", request(fields), true, fields);

    auto current = baseline();
    current.insert("bitrate", 34000);
    check("unrelated concurrent edit", edit, true, {{"volume", 0}, {"prediction", false}}, current);
    current.insert("volume", 92);
    check("conflicting change", edit, false, {}, current);
    current = baseline();
    current.insert("profileToken", "profile-b");
    check("profile replaced", edit, false, {}, current);
    check("backend unavailable", edit, false, {}, {});

    for (const auto &key : edit.keys()) {
        auto partial = edit;
        partial.remove(key);
        check("missing field", partial, false);
    }
    check("empty edit", request({}), false);
    auto forged = edit;
    forged.insert("expected", QJsonObject{{"fps", 60}, {"volume", 90}});
    check("mismatched expected keys", forged, false);
    forged.insert("expected", QJsonObject{{"prediction", 1}, {"volume", 90}});
    check("wrong original type", forged, false);
    forged = edit;
    forged.insert("bitrate", 30000);
    check("unannounced extra field", forged, false);

    // Include a good edit in every invalid request to catch partial writes.
    const struct { const char *key; QJsonValue value; } invalid[] = {
        {"fps", 59}, {"fps", 60.25}, {"fps", "30"}, {"fps", true},
        {"codec", 3}, {"codec", -1}, {"resolution", 4}, {"resolution", 2160},
        {"bitrate", -1}, {"bitrate", 1999}, {"bitrate", 100001}, {"bitrate", 1e15},
        {"volume", 129}, {"volume", -1}, {"volume", QJsonValue::Null},
        {"disconnectAction", 3}, {"suspendAction", 2}, {"startMicUnmuted", 1},
        {"diagnostics", QJsonArray{}}, {"prediction", "false"}, {"nativeMetal", 0},
        {"laptopProfile", 2}, {"directMapping", false}, {"metalActive", true},
        {"metalAvailable", false}, {"hdrAvailable", false}
    };
    for (const auto &bad : invalid)
        check(bad.key, request({{"showStats", true}, {bad.key, bad.value}}), false);
    current = baseline();
    current.insert("metalAvailable", false);
    current.insert("hdrAvailable", false);
    check("Metal unavailable", request({{"nativeMetal", false}}), false, {}, current);
    check("HDR unavailable", request({{"codec", 2}}), false, {}, current);
    current.insert("autoConnect", false);
    check("unknown setting", {{"profileToken", "profile-a"}, {"autoConnect", true},
          {"expected", QJsonObject{{"autoConnect", false}}}}, false, {}, current);
    std::printf("%d macOS preference cases passed\n", checked);
}
