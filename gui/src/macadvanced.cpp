// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include "macadvanced.h"
#include "qmlsettings.h"

#include <QMetaProperty>
#include <cmath>

// This is an allowlist, shared by the form and the write validator. Never
// enumerate the backend's properties: some hold credentials and host IDs.
QJsonArray macAdvancedFields(QmlSettings *qml)
{
    QJsonArray fields;
    auto append = [&](const char *key, const char *group, const char *label, QJsonObject details) {
        const int index = qml->metaObject()->indexOfProperty(key);
        if (index < 0)
            return; // Optional build features such as speech processing.
        const auto property = qml->metaObject()->property(index);
        if (!property.isWritable())
            return;
        details["key"] = key;
        details["group"] = group;
        details["label"] = label;
        details["value"] = QJsonValue::fromVariant(property.read(qml));
        fields.append(details);
    };
    auto flag = [&](const char *key, const char *group, const char *label) {
        append(key, group, label, {{"kind", "switch"}});
    };
    auto number = [&](const char *key, const char *group, const char *label, double min, double max, double step) {
        append(key, group, label, {{"kind", "number"}, {"min", min}, {"max", max}, {"step", step}});
    };
    auto choices = [&](const char *key, const char *group, const char *label, QStringList titles, QJsonArray values) {
        append(key, group, label, {{"kind", "choice"}, {"titles", QJsonArray::fromStringList(titles)}, {"values", values}});
    };
    auto pick = [&](const char *key, const char *group, const char *label, int start, const char *options) {
        auto titles = QString::fromUtf8(options).split('|');
        QJsonArray values;
        for (int i = 0; i < titles.size(); ++i)
            values.append(start + i);
        choices(key, group, label, titles, values);
    };
    auto rates = [&](const char *key, const char *group, const char *label) {
        choices(key, group, label, {"30 fps", "60 fps"}, {30, 60});
    };
    auto buffers = [&](const char *key, const char *group, const char *label) {
        QStringList titles{"Auto"};
        QJsonArray values{0};
        for (int i = 1; i <= 10; ++i) {
            titles << QString::number(i * 10) + " ms";
            values.append(i * 1920);
        }
        choices(key, group, label, titles, values);
    };
    auto button = [&](const char *key, const char *group, const char *label) {
        pick(key, group, label, 0, "Off|Cross|Circle|Square|Triangle|Left|Right|Up|Down|L1|R1|L3|R3|Options|Share|Touchpad|PS");
    };
    auto strings = [&](const char *key, const char *group, const char *label, QStringList devices, QString first) {
        QJsonArray values = QJsonArray::fromStringList(devices);
        values.prepend("");
        devices.prepend(first);
        choices(key, group, label, devices, values);
    };

    pick("resolutionLocalPS5", "PS5 at home", "Resolution", 1, "360p|540p|720p|1080p");
    rates("fpsLocalPS5", "PS5 at home", "Frame rate");
    number("bitrateLocalPS5", "PS5 at home", "Bitrate · kbps (0 for Auto)", 0, 100000, 1000);
    pick("codecLocalPS5", "PS5 at home", "Codec", 0, "H.264|HEVC|HEVC HDR");
    pick("resolutionLocalPS4", "PS4 at home", "Resolution", 1, "360p|540p|720p|1080p");
    rates("fpsLocalPS4", "PS4 at home", "Frame rate");
    number("bitrateLocalPS4", "PS4 at home", "Bitrate · kbps (0 for Auto)", 0, 100000, 1000);
    pick("resolutionRemotePS4", "PS4 away", "Resolution", 1, "360p|540p|720p|1080p");
    rates("fpsRemotePS4", "PS4 away", "Frame rate");
    number("bitrateRemotePS4", "PS4 away", "Bitrate · kbps (0 for Auto)", 0, 100000, 1000);
    pick("audioVideoDisabled", "Playback", "Stream content", 0, "Video and audio|Video only|Audio only|Neither");
    pick("windowType", "Playback", "Window size", 0, "Stream size|Custom|Resizable|Full screen|Zoom|Stretch");
    number("customResolutionWidth", "Playback", "Custom width · px", 0, 16384, 1);
    number("customResolutionHeight", "Playback", "Custom height · px", 0, 16384, 1);
    flag("fullscreenDoubleClick", "Playback", "Double-click for full screen");
    strings("decoder", "Rendering", "Hardware decoder", qml->availableDecoders().mid(1), "Software");
    pick("rendererBackend", "Rendering", "Fallback renderer", 0, "Vulkan|OpenGL");
    pick("videoPreset", "Rendering", "Quality", 0, "Fast|Default|High quality|Spatial upscaling|Advanced spatial upscaling|Custom");
    flag("directFrameMapping", "Rendering", "Direct frame mapping");
    flag("vSyncEnabled", "Rendering", "Vertical sync");
    flag("useZeroCopy", "Rendering", "Zero-copy decoding");
    flag("vulkanDeferredSwap", "Rendering", "Defer Vulkan swap");
    pick("placeboFrameMixer", "Rendering", "Frame mixer", 0, "None|Oversample|Hermite|Linear|Cubic");
    strings("audioOutDevice", "Audio", "Output", qml->availableAudioOutDevices(), "System default");
    strings("audioInDevice", "Audio", "Microphone", qml->availableAudioInDevices(), "System default");
    buffers("audioBufferSize", "Audio", "Audio buffer");
    flag("speechProcessing", "Audio", "Speech processing");
    number("noiseSuppressLevel", "Audio", "Noise suppression", 0, 60, 1);
    number("echoSuppressLevel", "Audio", "Echo suppression", 0, 60, 1);
    flag("iDROnFECFailureEnabled", "Network", "Request a keyframe after recovery fails");
    number("wifiDroppedNotif", "Network", "Dropped packet warning · %", 0, 100, 1);
    number("packetLossReportedMax", "Network", "Reported loss cap · %", 0, 100, 1);
    flag("portGuessingEnabled", "Network", "Use port prediction");
    number("portGuessCount", "Network", "Predicted ports", 0, 75, 1);
    number("portGuessSocketCount", "Network", "Sockets for prediction", 0, 500, 1);
    flag("buttonsByPosition", "Controller", "Map buttons by position");
    pick("rumbleHapticsIntensity", "Controller", "Rumble", 0, "Off|Very weak|Weak|Normal|Strong|Very strong");
    number("hapticOverride", "Controller", "Haptic intensity", 0, 2, 0.01);
    flag("dpadTouchEnabled", "D-pad touchpad", "Enable shortcut");
    number("dpadTouchIncrement", "D-pad touchpad", "Movement increment", 1, 1079, 1);
    button("dpadTouchShortcut1", "D-pad touchpad", "Button 1");
    button("dpadTouchShortcut2", "D-pad touchpad", "Button 2");
    button("dpadTouchShortcut3", "D-pad touchpad", "Button 3");
    button("dpadTouchShortcut4", "D-pad touchpad", "Button 4");
    flag("streamMenuEnabled", "Stream menu", "Enable shortcut");
    button("streamMenuShortcut1", "Stream menu", "Button 1");
    button("streamMenuShortcut2", "Stream menu", "Button 2");
    button("streamMenuShortcut3", "Stream menu", "Button 3");
    button("streamMenuShortcut4", "Stream menu", "Button 4");
    flag("streamerMode", "Privacy", "Hide identifying details");
    flag("logVerbose", "Privacy", "Verbose diagnostics");
    if (!qml->logSanitize())
        flag("logSanitize", "Privacy", "Redact sensitive log values");
    pick("displayTargetPrim", "Display", "Color primaries", 0, "Auto|ITU-R Rec. BT.601 NTSC (Standard Gamut)|ITU-R Rec. BT.601 PAL (Standard Gamut)|ITU-R Rec. BT.709 (Standard Gamut)|ITU-R Rec. BT.470 M (Standard Gamut)|EBU Tech. 3213-E (Standard Gamut)|ITU-R Rec. BT.2020 (Wide Gamut)|Apple RGB (Wide Gamut)|Adobe RGB (Wide Gamut)|ProPhoto RGB (Wide Gamut)|CIE 1931 RGB primaries (Wide Gamut)|DCI-P3 (Wide Gamut)|DCI-P3 with D65 white point (Wide Gamut)|Panasonic V-Gamut (Wide Gamut)|Sony S-Gamut (Wide Gamut)|Traditional film primaries with Illuminant C (Wide Gamut)|ACES Primaries #0 (Wide Gamut)|ACES Primaries #1 (Wide Gamut)");
    pick("displayTargetTrc", "Display", "Transfer curve", 0, "Auto|ITU-R Rec. BT.1886 (SDR)|IEC 61966-2-4 sRGB (SDR)|Linear light content (SDR)|IPure power gamma 1.8 (SDR)|Pure power gamma 2.0 (SDR)|Pure power gamma 2.2 (SDR)|Pure power gamma 2.4 (SDR)|Pure power gamma 2.6 (SDR)|Pure power gamma 2.8 (SDR)|ProPhoto RGB (SDR)|Digital Cinema Distribution Master (SDR)|ITU-R BT.2100 PQ / SMPTE ST2048 (HDR)|ITU-R BT.2100 HLG / ARIB STD-B67 (HDR)|Panasonic V-Log (HDR)|Sony S-Log1 (HDR)|Sony S-Log2 (HDR)");
    number("displayTargetPeak", "Display", "Peak", 0, 10000, 10);
    number("displayTargetContrast", "Display", "Contrast", -1, 1000000, 1000);
    pick("placeboUpscaler", "Scaling", "Upscaler", 0, "Custom|Nearest|Bilinear|Oversample|Bicubic|Gaussian|Catmull Rom|Lanczos|EwaLanczos|EwaLanczosSharp|EwaLanczosSharpest|FSR|FSRCNNX x2 8-0-4-1|FSRCNNX x2 16-0-4-1");
    pick("placeboPlaneUpscaler", "Scaling", "Plane upscaler", 0, "Chosen Upscaler|Nearest|Bilinear|Oversample|Bicubic|Gaussian|Catmull Rom|Lanczos|EwaLanczos|EwaLanczosSharp|EwaLanczosSharpest");
    pick("placeboDownscaler", "Scaling", "Downscaler", 0, "Custom|Box|Hermite|Bilinear|Bicubic|Gaussian|Catmull Rom|Mitchell|Lanczos");
    pick("placeboPlaneDownscaler", "Scaling", "Plane downscaler", 0, "Chosen Downscaler|Box|Hermite|Bilinear|Bicubic|Gaussian|Catmull Rom|Mitchell|Lanczos");
    number("placeboAntiringingStrength", "Scaling", "Antiringing strength", 0.00, 1.00, 0.01);
    flag("placeboDeinterlaceEnabled", "Deinterlacing", "Enabled");
    pick("placeboDeinterlacePreset", "Deinterlacing", "Preset", 0, "Default");
    pick("placeboDeinterlaceAlgorithm", "Deinterlacing", "Algorithm", 0, "Weave|Bob|Yadif|Bwdif");
    flag("placeboDeinterlaceSkipSpatial", "Deinterlacing", "Skip spatial");
    flag("placeboDebandEnabled", "Debanding", "Enabled");
    pick("placeboDebandPreset", "Debanding", "Preset", 0, "Custom|Default");
    number("placeboDebandIterations", "Debanding", "Iterations", 0, 16, 1);
    number("placeboDebandThreshold", "Debanding", "Threshold", 0.0, 1000.0, 0.1);
    number("placeboDebandRadius", "Debanding", "Radius", 0.0, 1000.0, 0.1);
    number("placeboDebandGrain", "Debanding", "Grain", 0.0, 1000.0, 0.1);
    flag("placeboSigmoidEnabled", "Sigmoid", "Enabled");
    pick("placeboSigmoidPreset", "Sigmoid", "Preset", 0, "Custom|Default");
    number("placeboSigmoidCenter", "Sigmoid", "Center", 0.00, 1.00, 0.01);
    number("placeboSigmoidSlope", "Sigmoid", "Slope", 1.0, 20.0, 0.1);
    flag("placeboColorAdjustmentEnabled", "Color", "Enabled");
    pick("placeboColorAdjustmentPreset", "Color", "Preset", 0, "Custom|Neutral");
    number("placeboColorAdjustmentBrightness", "Color", "Brightness", -1.00, 1.00, 0.01);
    number("placeboColorAdjustmentContrast", "Color", "Contrast", 0.0, 100.0, 0.1);
    number("placeboColorAdjustmentSaturation", "Color", "Saturation", 0.0, 100.0, 0.1);
    number("placeboColorAdjustmentHue", "Color", "Hue", 0.00, 6.28, 0.01);
    number("placeboColorAdjustmentGamma", "Color", "Gamma", 0.0, 100.0, 0.1);
    number("placeboColorAdjustmentTemperature", "Color", "Temperature", -1.143, 5.286, 0.001);
    flag("placeboPeakDetectionEnabled", "Peak detection", "Enabled");
    pick("placeboPeakDetectionPreset", "Peak detection", "Preset", 0, "Custom|Default|High Quality");
    number("placeboPeakDetectionPeakSmoothingPeriod", "Peak detection", "Peak smoothing period", 0.0, 1000.0, 0.1);
    number("placeboPeakDetectionSceneThresholdLow", "Peak detection", "Scene threshold low", 0.0, 100.0, 0.1);
    number("placeboPeakDetectionSceneThresholdHigh", "Peak detection", "Scene threshold high", 0.0, 100.0, 0.1);
    number("placeboPeakDetectionPeakPercentile", "Peak detection", "Peak percentile", 0.0, 100.0, 0.001);
    number("placeboPeakDetectionBlackCutoff", "Peak detection", "Black cutoff", 0.0, 100.0, 0.1);
    flag("placeboPeakDetectionAllowDelayedPeak", "Peak detection", "Allow delayed peak");
    flag("placeboColorMappingEnabled", "Color mapping", "Enabled");
    pick("placeboColorMappingPreset", "Color mapping", "Preset", 0, "Custom|Default|High Quality");
    pick("placeboGamutMappingFunction", "Gamut mapping", "Function", 0, "Clip|Perceptual|Soft Clip|Relative|Saturation|Absolute|Desaturate|Darken|Highlight|Linear");
    number("placeboGamutMappingPerceptualDeadzone", "Gamut mapping", "Perceptual deadzone", 0.00, 1.00, 0.01);
    number("placeboGamutMappingPerceptualStrength", "Gamut mapping", "Perceptual strength", 0.00, 1.00, 0.01);
    number("placeboGamutMappingColorimetricGamma", "Gamut mapping", "Colorimetric gamma", 0.00, 10.00, 0.01);
    number("placeboGamutMappingSoftClipKnee", "Gamut mapping", "Soft clip knee", 0.00, 1.00, 0.01);
    number("placeboGamutMappingSoftClipDesat", "Gamut mapping", "Soft clip desat", 0.00, 1.00, 0.01);
    number("placeboGamutMappingLut3dSizeI", "Gamut mapping", "3D LUT size i", 0, 1024, 1);
    number("placeboGamutMappingLut3dSizeC", "Gamut mapping", "3D LUT size c", 0, 1024, 1);
    number("placeboGamutMappingLut3dSizeH", "Gamut mapping", "3D LUT size h", 0, 1024, 1);
    flag("placeboGamutMappingLut3dTricubicEnabled", "Gamut mapping", "3D LUT tricubic enabled");
    flag("placeboGamutMappingGamutExpansionEnabled", "Gamut mapping", "Gamut expansion enabled");
    pick("placeboToneMappingFunction", "Tone mapping", "Function", 0, "Clip|Spline|St2094-40|St-2094-10|Bt2390|Bt2446a|Reinhard|Mobius|Hable|Gamma|Linear|Linear Light");
    number("placeboToneMappingKneeAdaptation", "Tone mapping", "Knee adaptation", 0.00, 1.00, 0.01);
    number("placeboToneMappingKneeMinimum", "Tone mapping", "Knee minimum", 0.00, 0.50, 0.01);
    number("placeboToneMappingKneeMaximum", "Tone mapping", "Knee maximum", 0.50, 1.00, 0.01);
    number("placeboToneMappingKneeDefault", "Tone mapping", "Knee default", 0.00, 1.00, 0.01);
    number("placeboToneMappingKneeOffset", "Tone mapping", "Knee offset", 0.50, 2.00, 0.01);
    number("placeboToneMappingSlopeTuning", "Tone mapping", "Slope tuning", 0.0, 10.0, 0.1);
    number("placeboToneMappingSlopeOffset", "Tone mapping", "Slope offset", 0.00, 1.00, 0.01);
    number("placeboToneMappingSplineContrast", "Tone mapping", "Spline contrast", 0.00, 1.50, 0.01);
    number("placeboToneMappingReinhardContrast", "Tone mapping", "Reinhard contrast", 0.00, 1.00, 0.01);
    number("placeboToneMappingLinearKnee", "Tone mapping", "Linear knee", 0.00, 1.00, 0.01);
    number("placeboToneMappingExposure", "Tone mapping", "Exposure", 0.0, 10.0, 0.1);
    flag("placeboToneMappingInverseToneMappingEnabled", "Tone mapping", "Inverse tone mapping enabled");
    pick("placeboToneMappingMetadata", "Tone mapping", "Metadata", 0, "Any|None|HDR10|HDR10 Plus|Cie_y");
    number("placeboToneMappingToneLutSize", "Tone mapping", "Tone lut size", 0, 4096, 1);
    number("placeboToneMappingContrastRecovery", "Tone mapping", "Contrast recovery", 0.00, 2.00, 0.01);
    number("placeboToneMappingContrastSmoothness", "Tone mapping", "Contrast smoothness", 1.0, 32.0, 0.1);
    return fields;
}

bool applyMacAdvanced(QmlSettings *qml, const QJsonObject &edits, const QJsonObject &expected)
{
    if (!qml || edits.isEmpty() || edits.keys() != expected.keys())
        return false;
    QList<QPair<QMetaProperty, QVariant>> writes;
    const auto renderer = edits.value("rendererBackend").toInt(qml->rendererBackend());
    if ((edits.contains("logSanitize") && !edits["logSanitize"].toBool())
        || (edits["logVerbose"].toBool() && !edits["logSanitize"].toBool(qml->logSanitize())))
        return false;
    for (auto field : macAdvancedFields(qml)) {
        const auto def = field.toObject();
        const QString key = def["key"].toString();
        if (!edits.contains(key))
            continue;
        if (expected[key] != def["value"])
            return false;
        const auto val = edits.value(key);
        const auto kind = def.value("kind").toString();
        if (kind == "switch") {
            if (!val.isBool())
                return false;
        } else if (kind == "choice") {
            if (!def["values"].toArray().contains(val) || (key == "codecLocalPS5" && renderer == 1 && val.toInt() == 2))
                return false;
        } else {
            const double n = val.toDouble();
            if (!val.isDouble() || !std::isfinite(n) || n < def["min"].toDouble() || n > def["max"].toDouble()
                || (def["step"].toDouble() >= 1 && std::floor(n) != n)
                || (key.startsWith("bitrate") && n > 0 && n < 2000)
                || ((key == "displayTargetPeak" || key == "displayTargetContrast") && n > 0 && n < 10))
                return false;
        }
        const auto prop = qml->metaObject()->property(qml->metaObject()->indexOfProperty(key.toUtf8()));
        auto value = val.toVariant();
        if (!value.convert(prop.metaType()))
            return false;
        writes.append({prop, value});
    }
    if (writes.size() != edits.size())
        return false;
    for (const auto &write : writes)
        if (!write.first.write(qml, write.second))
            return false;
    return true;
}
