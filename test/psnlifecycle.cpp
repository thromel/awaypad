// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "psnrecovery.h"

#include <QDir>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QWindow>
#include <cstdio>
#include <cstdlib>
#include <memory>

// Only the enums and the uppercase property must be declared in C++.
class TestWindow : public QObject
{
    Q_OBJECT
    Q_PROPERTY(double ZoomFactor MEMBER zoom CONSTANT)
public:
    enum class VideoMode { Normal, Stretch, Zoom };
    Q_ENUM(VideoMode)
    enum class VideoPreset { Fast, Default, HighQuality, HighQualitySpatial, HighQualityAdvancedSpatial, Custom };
    Q_ENUM(VideoPreset)
    double zoom = 1;
};

// No backend, preferences, or networking objects are created. The real QML
// components bind to this stand-in, which records only user actions.
static const char fixture[] = R"(
import QtQuick
import org.streetpea.chiaking
QtObject {
    property bool autoConnect: false
    property bool discoveryEnabled: false
    property bool signedIn: true
    property bool psnCanCancel: false
    property bool psnBusy: false
    property bool psnNeedsLogin: false
    property bool psnCanReconnect: false
    property string psnStatus: "Offline"
    property int refreshes: 0
    property int retries: 0
    property int stops: 0
    property int cancelCount: 0
    property int signIns: 0
    property int returns: 0
    property int sleepRequests: 0
    property var controllers: []
    property var hosts: []
    property var settings: ({ psnAuthToken: signedIn, audioVideoDisabled: 0, audioVolume: 100, dpadTouchEnabled: false,
                             showStreamStats: false, streamerMode: false, wifiDroppedNotif: false })
    property QtObject stream: QtObject {
        property bool connected: true
        property bool muted: false
        property bool cantDisplay: false
        property string host: "fixture"
        property int averagePacketLoss: 0
        property int framesLost: 0
        property real measuredBitrate: 0
    }
    property QtObject session: null
    property QtObject window: ChiakiWindow {
        property int runtimeRendererBackend: 0
        property int videoMode: 0
        property int videoPreset: 1
        property bool hasVideo: false
        property bool loadingTransitionComplete: false
        property bool keepVideo: false
        property int droppedFrames: 0
        property real pendingFrameAge: 0
        property real queueDepthAverage: 0
        signal menuRequested()
        function setOverlayInteractionActive(value) {}
        function setStatsOverlayActive(value) {}
        function requestOverlayUpdate() {}
        function noteLoadingTransitionComplete() {}
        function grabInput() {}
        function releaseInput() {}
    }
    signal wakeupStartFailed()
    signal sessionError(string title, string text)
    signal sessionPinDialogRequested()
    signal sessionStopDialogRequested()
    function refreshPsnToken() { ++refreshes; psnBusy = true }
    function retryPsn() { ++retries; psnBusy = true }
    function stopAutoConnect() { ++cancelCount }
    function psnCancel(stopThread) { ++cancelCount }
    function stopSession(sleep) { ++stops; if (sleep !== false) ++sleepRequests }
    function showMainView() { ++returns }
    function showPSNTokenDialog(url, expired) { if (url === false && expired === true) ++signIns }
}
)";

static void check(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "PSN lifecycle failed: %s\n", what);
        std::exit(EXIT_FAILURE);
    }
}

using Object = std::unique_ptr<QObject>;

static Object create(QQmlComponent &component)
{
    if (component.isError())
        std::fprintf(stderr, "%s\n", qPrintable(component.errorString()));
    check(component.isReady(), "component not ready");
    Object object(component.create());
    check(bool(object), "component creation");
    return object;
}

static QQuickItem *click(QObject *view, const QString &text, bool menu = false)
{
    for (auto *button : view->findChildren<QQuickItem *>()) {
        if (button->property("text").toString() != text || !button->isEnabled())
            continue;
        // The stream embeds both overlays. Select its inline control only.
        if (menu ? (button->window() != qobject_cast<QWindow *>(view)) : !button->isVisible())
            continue;
        check(QMetaObject::invokeMethod(button, "clicked"), "click control");
        return button;
    }
    check(false, qPrintable("missing action " + text));
    return nullptr;
}

static void testWake()
{
    PsnRecovery::Wake wake;
    check(!wake.start(true), "wait for the previous session");
    for (int i = 0; i <= PsnRecovery::Wake::maxAttempts; ++i)
        check(!wake.begin(), "stale timer cannot spend a retry");
    check(wake.attempts == 0 && wake.stopped() && !wake.stopped(), "teardown arms exactly once");
    check(wake.begin() && wake.attempts == 1, "first real attempt");
    wake.cancel();
    check(!wake.begin() && !wake.stopped(), "late timer ignored after disconnect");
    wake.start(true);
    wake.cancel();
    check(!wake.stopped() && !wake.begin(), "canceled during teardown");
    check(wake.start(false) && !wake.stopped() && wake.begin(), "quit before wake");
}

int main(int argc, char **argv)
{
    testWake();
    QTemporaryDir temp;
    check(temp.isValid() && argc == 2, "scratch directory and QML path");
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QUICK_BACKEND", "software");
    qputenv("QML_DISABLE_DISK_CACHE", "1");
    for (auto var : {"HOME", "XDG_CACHE_HOME", "XDG_CONFIG_HOME"})
        qputenv(var, temp.path().toUtf8());
    QGuiApplication app(argc, argv);
    check(app.platformName() == "offscreen", "offscreen platform");
    qmlRegisterType<TestWindow>("org.streetpea.chiaking", 1, 0, "ChiakiWindow");
    QQmlEngine engine;
    QQmlComponent model(&engine);
    model.setData(fixture, QUrl("qrc:/OfflineFixture.qml"));
    Object mock = create(model);
    engine.rootContext()->setContextProperty("Chiaki", mock.get());
    engine.rootContext()->setContextProperty("root", mock.get());
    const auto view = [&](const QString &file) {
        QQmlComponent component(&engine, QUrl::fromLocalFile(QDir(argv[1]).absoluteFilePath(file)));
        return create(component);
    };
    const auto count = [&](const char *name) { return mock->property(name).toInt(); };
    {
        auto consoles = view("MainView.qml");
        auto *refresh = click(consoles.get(), "Refresh PSN Hosts");
        check(count("refreshes") == 1 && !refresh->isEnabled(), "manual refresh disables duplicate requests");
        mock->setProperty("psnBusy", false);
        check(refresh->isEnabled() && refresh->isVisible(), "refresh available again after completion");
        mock->setProperty("signedIn", false);
        check(!refresh->isVisible(), "refresh hidden when signed out");
        mock->setProperty("signedIn", true);
    }
    {
        auto automatic = view("AutoConnectView.qml");
        click(automatic.get(), "Retry");
        click(automatic.get(), "Cancel");
        check(count("retries") == 1 && count("cancelCount") == 1 && count("returns") == 1, "auto retry and cancel");
        mock->setProperty("psnBusy", false);
        mock->setProperty("psnNeedsLogin", true);
        click(automatic.get(), "Sign in");
        check(count("signIns") == 1, "auto login");
    }
    {
        auto remote = view("PsnView.qml");
        click(remote.get(), "Sign in");
        click(remote.get(), "Show consoles");
        check(count("signIns") == 2 && count("cancelCount") == 1, "failed login remains actionable");
    }
    mock->setProperty("psnNeedsLogin", false);
    mock->setProperty("psnCanReconnect", true);
    {
        auto remote = view("PsnView.qml");
        click(remote.get(), "Retry connection");
        mock->setProperty("session", mock->property("stream"));
        click(remote.get(), "Cancel");
        check(count("cancelCount") == 2 && count("returns") == 2, "wait for cancellation acknowledgement");
        mock->setProperty("psnBusy", false);
        mock->setProperty("session", QVariant::fromValue<QObject *>(nullptr));
        check(count("returns") == 3 && count("retries") == 2, "terminal session returns to console list");
    }
    {
        mock->setProperty("psnBusy", true);
        mock->setProperty("psnCanReconnect", false);
        mock->setProperty("session", mock->property("stream"));
        auto waking = view("PsnView.qml");
        mock->setProperty("session", QVariant::fromValue<QObject *>(nullptr));
        check(count("returns") == 3, "old session quit does not dismiss wake progress");
        click(waking.get(), "Cancel");
        check(count("cancelCount") == 3 && count("returns") == 4, "cancel waiting for network");
    }
    mock->setProperty("psnBusy", false);
    mock->setProperty("session", mock->property("stream"));
    for (auto file : {"StreamView.qml", "StreamMenuWindow.qml"}) {
        auto menu = view(file);
        if (qobject_cast<QQuickItem *>(menu.get())) {
            auto *window = mock->property("window").value<QObject *>();
            check(menu->property("sessionLoading").toBool(), "link alone is not a video frame");
            window->setProperty("loadingTransitionComplete", true);
            check(!menu->property("sessionLoading").toBool(), "first visible frame ends loading");
            check(QMetaObject::invokeMethod(window, "menuRequested"), "open inline menu");
        }
        click(menu.get(), "Disconnect", true);
        for (auto *window : app.allWindows())
            check(!window->isVisible(), "no window presented");
    }
    check(count("stops") == 2 && count("sleepRequests") == 0, "both menus leave console awake");
    return EXIT_SUCCESS;
}

#include "psnlifecycle.moc"
