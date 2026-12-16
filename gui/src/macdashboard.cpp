// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include "macdashboard.h"
#include "macpreferences.h"
#include "qmlbackend.h"

#include <chiaki/time.h>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QWindow>

// All calls in both directions run on the GUI thread. Swift copies the JSON
// during each call. The engine owns all session, pairing and authentication data.
extern "C" {
using DashboardAction = void (*)(void *, const char *, const char *);
void *awaypad_create(void *view, void *owner, DashboardAction callback, int preview);
void awaypad_update(void *shell, const char *json);
void awaypad_menu(void *shell);
void awaypad_destroy(void *shell);
}

MacDashboard::MacDashboard(QmlMainWindow *window, QmlBackend *backend, QObject *root)
    : QObject(window), window(window), backend(backend), root(root)
{
    shell = awaypad_create(reinterpret_cast<void *>(window->winId()), this,
        [](void *owner, const char *name, const char *json) {
            auto *bridge = static_cast<MacDashboard *>(owner);
            const auto args = QJsonDocument::fromJson(json).object();
            const QString action = QString::fromUtf8(name);
            // Never mutate a published SwiftUI model during its own view update.
            QMetaObject::invokeMethod(bridge, [bridge, action, args] {
                bridge->dispatch(action, args);
            }, Qt::QueuedConnection);
        }, 0);
    if (!shell) {
        root->setProperty("nativeDashboard", false);
        return;
    }
    updates.setSingleShot(true);
    connect(&updates, &QTimer::timeout, this, [this] { refresh(); });
    connect(root, SIGNAL(nativeRouteChanged()), &updates, SLOT(start()));
    auto schedule = [this] { updates.start(); };
    connect(backend, &QmlBackend::hostsChanged, this, schedule);
    connect(backend, &QmlBackend::sessionChanged, this, schedule);
    connect(backend, &QmlBackend::psnStatusChanged, this, schedule);
    connect(backend, &QmlBackend::psnTokenChanged, this, schedule);
    connect(backend, &QmlBackend::autoConnectChanged, this, schedule);
    connect(backend, &QmlBackend::controllersChanged, this, schedule);
    connect(backend, &QmlBackend::discoveryEnabledChanged, this, schedule);
    connect(window, &QWindow::activeChanged, this, schedule);
    connect(backend, &QmlBackend::wakeupStartInitiated, this, [this] {
        wakeFailed = false;
        updates.start();
    });
    connect(backend, &QmlBackend::wakeupStartFailed, this, [this] {
        wakeFailed = true;
        updates.start();
    });
    initSetup();
    metrics.setInterval(1000);
    connect(&metrics, &QTimer::timeout, this, &MacDashboard::sendMetrics);
    refresh();
}

MacDashboard::~MacDashboard()
{
    if (shell)
        awaypad_destroy(shell);
}

QString MacDashboard::route() const
{
    return root->property("nativeRoute").toString();
}

bool MacDashboard::toggleMenu()
{
    if (!shell || route() != "stream" || !backend->qmlSession() || window->grab_input)
        return false;
    sendMetrics();
    awaypad_menu(shell);
    return true;
}

void MacDashboard::blockInput(bool block)
{
    if (window->dashboard_input == block)
        return;
    window->dashboard_input = block;
    if (auto *session = backend->qmlSession())
        session->BlockInput(block || window->grab_input);
    if (block)
        window->setCursor(Qt::ArrowCursor);
    else if (!window->grab_input && window->hasVideo() && backend->macProfileSettings()->GetHideCursor())
        window->setCursor(Qt::BlankCursor);
}

void MacDashboard::send(const QJsonObject &data)
{
    const auto encoded = QJsonDocument(data).toJson(QJsonDocument::Compact);
    awaypad_update(shell, encoded.constData());
}

void MacDashboard::sendMetrics()
{
    auto *session = backend->qmlSession();
    if (!session || route() != "stream") {
        metrics.stop();
        return;
    }
    QJsonObject info{
        {"muted", session->GetMuted()}, {"mbps", session->GetMeasuredBitrate()},
        {"loss", session->GetAveragePacketLoss()}, {"volume", backend->qmlSettings()->audioVolume()},
        {"fullscreen", window->windowState() == Qt::WindowFullScreen},
        {"renderer", window->metalVideoVisible() ? "Metal" : "Composited"}
    };
    if (auto *trace = backend->frameDiagnostics(); trace && window->metalVideoVisible()) {
        const double fps = trace->recentPresentedFps(chiaki_time_now_monotonic_us());
        if (fps > 0)
            info["fps"] = fps;
    }
    send({{"metrics", info}});
}

// Missing timing stages stay absent. A missing sample is different from 0 ms.
static QJsonObject timingReport(FrameDiagnostics *trace)
{
    if (!trace)
        return {};
    const auto s = trace->snapshot().summary;
    if (!s.frames)
        return {};
    QJsonObject report{
        {"frames", double(s.frames)}, {"presented", double(s.presented)},
        {"submitted", double(s.submitted)}, {"lost", double(s.lost)},
        {"repaired", double(s.repaired)}, {"superseded", double(s.superseded)},
        {"discarded", double(s.discarded)}, {"dropped", double(s.dropped)},
        {"skipCount", double(s.skipped)}, {"repeated", double(s.repeated)},
        {"fallback", double(s.fallback)}, {"failed", double(s.failed)},
        {"interrupted", double(s.interrupted)}
    };
    if (s.intervalSamples) {
        report["fps"] = s.presentedFps;
        report["interval"] = s.intervalP95Ms;
        report["gaps"] = double(s.gaps);
        report["waits"] = double(s.gapsWithReceiveWait);
    }
    if (s.localSamples)
        report["display"] = s.localP95Ms;
    if (s.packetSamples)
        report["packet"] = s.packetP95Ms;
    if (s.gpuSamples)
        report["gpu"] = s.gpuP95Ms;
    if (s.presented || s.skipped || s.repeated)
        report["skipped"] = s.skipPercent;
    return report;
}

void MacDashboard::refresh(const QString &notice)
{
    const auto page = route();
    if (page != "stream") {
        metrics.stop();
        blockInput(false);
        settingsVisible = false;
    }
    auto *settings = backend->macProfileSettings();
    QJsonArray consoles;
    // Only expose the display name and capabilities to the UI. Reject clicks
    // on a stale list instead of dispatching a row index to a different host.
    const auto hosts = backend->hosts();
    if (hosts != lastHosts) {
        ++revision;
        lastHosts = hosts;
    }
    for (qsizetype i = 0; i < hosts.size(); ++i) {
        const auto host = hosts[i].toMap();
        if (!host.value("display").toBool())
            continue;
        const bool local = host.value("discovered").toBool();
        const bool manual = host.value("manual").toBool();
        const bool registered = host.value("registered").toBool();
        const bool ps5 = host.value("ps5", true).toBool();
        const QString label = settings->GetStreamerMode() || (manual && !registered)
                ? (ps5 ? tr("PlayStation 5") : tr("PlayStation 4")) : host.value("name").toString();
        consoles.append(QJsonObject{
            {"index", int(i)}, {"name", label}, {"ps5", ps5}, {"registered", registered},
            {"transport", local ? "Local network" : manual ? "Manual" : "PlayStation Network"},
            {"standby", host.value("state").toString() == "standby"},
            {"canWake", registered && !local && manual}
        });
    }
    const QString status = page == "auto" && wakeFailed ? tr("The console did not wake in time.") : backend->psnStatus();
    QJsonObject data{
        {"route", page}, {"revision", revision}, {"hosts", consoles},
        {"preferences", macPreferences(backend)}, {"psnStatus", status},
        {"session", backend->qmlSession() != nullptr}, {"busy", backend->psnBusy()},
        {"signedIn", !settings->GetPsnAuthToken().isEmpty() && !backend->psnNeedsLogin()},
        {"needsLogin", backend->psnNeedsLogin()}, {"canCancel", backend->psnCanCancel()},
        {"canReconnect", backend->psnCanReconnect()}, {"discovery", backend->discoveryEnabled()},
        {"controllers", int(backend->qmlControllers().size())},
        {"registered", int(settings->GetRegisteredHosts().size())}
    };
    if (!notice.isNull())
        data["notice"] = notice;
    if (page == "library" || page == "auto" || page == "psn")
        data["report"] = timingReport(backend->frameDiagnostics());
    send(data);
}

void MacDashboard::dispatch(const QString &action, const QJsonObject &args)
{
    const auto page = route();
    auto *session = backend->qmlSession();
    auto invoke = [this](const char *method) { QMetaObject::invokeMethod(root, method); };
    if (action == "setup") {
        handleSetup(args);
        return;
    }
    if (!setupPage.isEmpty() && action != "settingsVisibility" && action != "hudVisibility"
            && action != "refreshTimings" && action != "snapshot")
        return;
    if (action == "advanced" || action == "profiles" || action == "manual" || action == "signIn" || action == "pair") {
        if (!session || (action == "advanced" && page == "stream"))
            openSetup(action);
        return;
    }
    if (action == "settingsVisibility") {
        settingsVisible = args.value("visible").toBool() && page == "stream";
        blockInput(settingsVisible || metrics.isActive());
        return;
    }
    if (action == "hudVisibility") {
        const bool visible = args.value("visible").toBool() && page == "stream";
        blockInput(visible || settingsVisible);
        if (visible) {
            sendMetrics();
            metrics.start();
        } else
            metrics.stop();
        return;
    }
    if (action == "snapshot") {
        refresh();
    } else if (action == "savePreferences") {
        const bool saved = applyMacPreferences(backend, args);
        refresh(saved ? tr("Settings saved.") : tr("Settings changed or unavailable. Reopen Settings and try again."));
    } else if (action == "refreshTimings") {
        send({{"report", timingReport(backend->frameDiagnostics())}});
    } else if (action == "exportTimings") {
        // Freeze before the save sheet opens. Only the existing relative-time
        // CSV leaves the collector. No destination path crosses this bridge.
        auto *trace = backend->frameDiagnostics();
        const auto snapshot = trace ? trace->snapshot() : FrameDiagnostics::Snapshot{};
        const auto csv = snapshot.summary.frames ? QString::fromStdString(snapshot.csv()) : QStringLiteral("");
        send({{"timingCSV", csv}});
    } else if (action == "laptop") {
        backend->openLaptopSettings(false);
    } else if (page == "stream" && session) {
        if (action == "disconnect")
            backend->stopSession(false);
        else if (action == "homeButton")
            backend->sessionGoHome();
        else if (action == "mute")
            session->ToggleMute();
        else if (action == "volume") {
            const int volume = args.value("value").toInt(-1);
            if (volume >= 0 && volume <= 128)
                backend->qmlSettings()->setAudioVolume(volume);
        } else if (action == "fullscreen") {
            if (window->windowState() == Qt::WindowFullScreen)
                window->normalTime();
            else
                window->fullscreenTime();
        } else if (action == "legacyMenu")
            emit window->menuRequested();
        if (metrics.isActive() && action != "disconnect" && action != "volume")
            sendMetrics();
    } else if (page == "library" || page == "auto" || page == "psn") {
        if (action == "cancel")
            invoke("cancelNativeConnection");
        else if (action == "retry" && !backend->psnBusy())
            invoke("retryNativeConnection");
        else if (action == "refresh" && !session && !backend->psnBusy())
            backend->refreshPsnToken();
        else if (page == "library" && !session) {
            if (action == "discovery")
                backend->setDiscoveryEnabled(!backend->discoveryEnabled());
            else if (action == "connect" || action == "wake") {
                const int index = args.value("index").toInt(-1);
                if (index < 0 || index >= lastHosts.size() || args.value("revision").toInt(-1) != revision
                    || lastHosts != backend->hosts()) {
                    refresh(tr("The console list changed. Choose a console again."));
                    return;
                }
                const auto host = lastHosts.at(index).toMap();
                if (!host.value("display").toBool())
                    return;
                if (action == "connect")
                    backend->connectToHost(index, host.value("discovered").toBool() ? host.value("name").toString() : QString());
                else if (host.value("manual").toBool() && host.value("registered").toBool() && !host.value("discovered").toBool())
                    backend->wakeUpHost(index);
            }
        }
    }
}

int MacDashboard::preview(QGuiApplication &app)
{
    // Never instantiate Settings, discovery, a PSN object or a stream in this mode.
    QWindow window;
    window.setTitle(QStringLiteral("AwayPad — Offline Preview"));
    window.setMinimumSize({640, 460});
    window.resize(1000, 680);
    window.show();
    auto *shell = awaypad_create(reinterpret_cast<void *>(window.winId()), nullptr, nullptr, 1);
    if (!shell)
        return 1;
    const int result = app.exec();
    awaypad_destroy(shell);
    return result;
}

bool MacDashboard::handleKey(QKeyEvent *event)
{
    if (!shell || window->grab_input)
        return false;
    if (!window->dashboard_input) {
        if (window->hasVideo() && backend->qmlSession())
            return false;
        const auto page = route();
        if (page != "library" && page != "auto" && page != "psn")
            return false;
    }

    // Stop both halves of a key from reaching an invisible QML selection.
    // Let AppKit handle Quit and Close, and the existing shortcut toggle the HUD.
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        if (event->key() == Qt::Key_Q || event->key() == Qt::Key_W) {
            event->ignore();
            return true;
        }
        if (window->dashboard_input && event->key() == Qt::Key_O && !event->isAutoRepeat())
            return false;
    }
    event->accept();
    if (window->dashboard_input || event->type() != QEvent::KeyPress || !window->isActive()
        || (event->modifiers() & ~Qt::KeypadModifier))
        return true;

    switch (event->key()) {
    case Qt::Key_Up:
    case Qt::Key_Left:
        send({{"navigation", "previous"}});
        break;
    case Qt::Key_Down:
    case Qt::Key_Right:
        send({{"navigation", "next"}});
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        if (!event->isAutoRepeat())
            send({{"navigation", "activate"}});
        break;
    case Qt::Key_Escape:
        if (!event->isAutoRepeat())
            send({{"navigation", "cancel"}});
        break;
    case Qt::Key_Menu:
        if (!event->isAutoRepeat())
            send({{"navigation", "settings"}});
        break;
    }
    return true;
}
