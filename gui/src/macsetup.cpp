// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include "macdashboard.h"
#include "macadvanced.h"
#include "macsetupvalidation.h"
#include "qmlbackend.h"
#include "psnaccountid.h"

#include <QDesktopServices>
#include <QKeySequence>
#include <QUuid>

namespace Valid = MacSetupValidation;

void MacDashboard::initSetup()
{
    connect(backend, &QmlBackend::nativeSetupRequested, this, [this](const QString &page) {
        openSetup(page);
    });
    connect(backend, &QmlBackend::registDialogRequested, this, [this] {
        openSetup("pair", true);
    });
    connect(backend, &QmlBackend::psnRenameRequested, this, [this](const QString &duid) {
        renameCandidate = duid;
        openSetup("rename");
    });
    connect(backend, &QmlBackend::sessionPinDialogRequested, this, [this] { openSetup("pin"); });
    connect(backend, &QmlBackend::sessionChanged, this, [this](StreamSession *session) {
        if (!setupPage.isEmpty() && ((setupPage == "pin") != bool(session)))
            finishSetup();
    });
}

void MacDashboard::openSetup(const QString &page, bool discovered)
{
    const bool advanced = page == "advanced" || page == "consoles" || page == "display" || page == "scaling" || page == "color";
    if (backend->qmlSession() && !advanced && page != "pin")
        return;
    // A profile may expire while a settings window is closing. Its close
    // callback is queued, so retain the prompt until the current form finishes.
    if (!setupPage.isEmpty() && page != "pin") {
        if (page != setupPage && (page == "signIn" || page == "rename"))
            deferredSetup = page;
        return;
    }
    if (pairing || signingIn)
        return;
    auto *qml = backend->qmlSettings();
    setupProfile = backend->macProfileSettings();
    setupPage = page;
    loginState.clear();
    setupAddress.clear();
    automaticPairing = false;
    setupHosts = qml->registeredHosts();
    setupHidden = backend->hiddenHosts();
    QJsonArray labels;
    int selected = -1;
    for (int i = 0; i < setupHosts.size(); ++i) {
        const auto host = setupHosts.at(i).toMap();
        if (host["mac"].toString() == qml->autoConnectMac())
            selected = i;
        labels.append(qml->streamerMode() ? tr("Console %1").arg(i + 1) : host["name"].toString());
    }
    QJsonObject data{{"id", ++setupID}, {"streaming", bool(backend->qmlSession())}, {"page", page}, {"labels", labels}, {"automatic", selected},
                     {"hasAccount", !setupProfile->GetPsnAccountId().isEmpty()},
                     {"profile", qml->currentProfile()}, {"profiles", QJsonArray::fromStringList(setupProfile->GetProfiles())}};
    if (advanced) {
        qml->refreshAudioDevices();
        data["fields"] = macAdvancedFields(qml);
        QJsonArray hidden;
        for (const auto &row : setupHidden)
            hidden.append(qml->streamerMode() ? tr("Hidden console %1").arg(hidden.size() + 1)
                                            : row.toMap()["name"].toString());
        data["hidden"] = hidden;
        data["bindings"] = QJsonArray::fromVariantList(qml->controllerMapping());
    }
    if (page == "pair" && discovered) {
        const auto &server = backend->regist_dialog_server;
        setupAddress = server.GetHostAddr();
        automaticPairing = !server.duid.isEmpty() && !server.registered;
        data["selectedHost"] = !setupAddress.isEmpty();
        data["ps5"] = server.IsPS5();
        data["canAutoPair"] = automaticPairing;
    }
    send({{"setup", data}});
}

void MacDashboard::setupMessage(const QString &notice, bool busy)
{
    send({{"setupStatus", QJsonObject{{"id", setupID}, {"message", notice}, {"busy", busy}}}});
}

void MacDashboard::finishSetup(const QString &notice)
{
    if (pairing) {
        pairing->disconnect(this);
        pairing->deleteLater();
        pairing = nullptr;
    }
    if (signingIn && backend->psn_login && !backend->qmlSession()) {
        backend->cancelPsnRequests();
        backend->setPsnStatus();
    }
    signingIn = false;
    setupPage.clear();
    loginState.clear();
    setupAddress.clear();
    setupHosts.clear();
    setupHidden.clear();
    if (!deferredSetup.isEmpty()) {
        const auto pending = deferredSetup;
        const auto profile = setupProfile;
        deferredSetup.clear();
        QTimer::singleShot(0, this, [this, pending, profile] {
            if (profile && profile == backend->macProfileSettings() && !backend->qmlSession())
                openSetup(pending);
        });
    }
    setupProfile = nullptr;
    send({{"closeSetup", setupID}});
    refresh(notice);
}

void MacDashboard::handleSetup(const QJsonObject &args)
{
    if (setupPage.isEmpty() || args["id"].toInt(-1) != setupID)
        return;
    const auto op = args["op"].toString();
    auto *qml = backend->qmlSettings();
    if (!setupProfile || setupProfile != backend->macProfileSettings()) {
        finishSetup(tr("The profile changed. Open the form again."));
        return;
    }
    if (op == "cancel") {
        const bool pin = setupPage == "pin";
        finishSetup();
        if (pin)
            backend->stopSession(false);
        return;
    }
    if (pairing || signingIn)
        return;
    const auto pin = args["pin"].toString();
    if (setupPage == "pin" && op == "unlock" && backend->qmlSession() && Valid::digits(pin, 4)) {
        finishSetup();
        backend->enterPin(pin);
        return;
    }
    const bool advanced = setupPage == "advanced" || setupPage == "consoles" || setupPage == "display" || setupPage == "scaling" || setupPage == "color";
    if (advanced && op == "apply") {
        if (!applyMacAdvanced(qml, args["edits"].toObject(), args["expected"].toObject()))
            return setupMessage(tr("These values are invalid or changed elsewhere. Reopen Advanced and check your edits."));
        finishSetup(tr("Advanced settings saved."));
        return;
    }
    if (backend->qmlSession())
        return setupMessage(tr("Finish the current session first."));
    if (setupHosts != qml->registeredHosts())
        return finishSetup(tr("Your console list changed. Open the form again."));
    const int index = args["index"].toInt(-2);
    const bool known = index >= 0 && index < setupHosts.size();
    if (advanced && op == "unhide") {
        if (setupHidden != backend->hiddenHosts() || index < 0 || index >= setupHidden.size())
            return setupMessage(tr("Hidden consoles changed. Reopen Advanced."));
        backend->unhideHost(setupHidden[index].toMap()["mac"].toString());
        return finishSetup(tr("Console visible again."));
    }
    if (advanced && op == "logs") {
        const bool opened = QDesktopServices::openUrl(QUrl::fromLocalFile(qml->logDirectory()));
        return setupMessage(opened ? tr("Opened log folder.") : tr("No log folder available yet."));
    }
    if (advanced && op == "binding") {
        const auto bindings = qml->controllerMapping();
        if (index < 0 || index >= bindings.size())
            return;
        const auto row = bindings.at(index).toMap();
        const auto seq = QKeySequence::fromString(args["key"].toString(), QKeySequence::PortableText);
        if (seq.count() != 1 || seq[0].key() == Qt::Key_unknown || seq[0].keyboardModifiers() != Qt::NoModifier
                || row["keyName"].toString() != args["previous"].toString())
            return setupMessage(tr("Enter one key without modifiers, such as W, Space or Left."));
        qml->changeControllerKey(row["buttonValue"].toInt(), seq[0].key());
        return finishSetup(tr("Keyboard mapping saved."));
    }
    if ((advanced || setupPage == "profiles") && op == "profile") {
        const auto name = args["name"].toString();
        const auto existing = setupProfile->GetProfiles();
        if (args["create"].toBool() ? (name.isEmpty() || existing.contains(name, Qt::CaseInsensitive))
                                    : (!name.isEmpty() && !existing.contains(name)))
            return setupMessage(tr("Choose an existing profile or enter a new, unique name."));
        if (args["create"].toBool() && !Valid::profile(name))
            return setupMessage(tr("Use a unique name of up to 48 letters, digits, spaces, hyphens or underscores."));
        if (backend->psnBusy())
            return setupMessage(tr("Wait for PSN discovery to finish."));
        finishSetup();
        qml->setCurrentProfile(name);
        return;
    }
    if (advanced && op == "automatic" && (known || index == -1)) {
        qml->setAutoConnectMac(known ? setupHosts[index].toMap()["mac"].toString() : QString());
        return finishSetup(tr("Auto-connect updated for the next launch."));
    }
    if (advanced && op == "consolePin" && known && Valid::digits(pin, 4)) {
        auto host = setupProfile->GetRegisteredHosts().at(index);
        host.SetConsolePin(host, pin);
        setupProfile->AddRegisteredHost(host);
        return finishSetup(tr("Console PIN saved."));
    }
    if (setupPage == "rename" && op == "verify" && !renameCandidate.isEmpty()) {
        auto candidate = renameCandidate;
        finishSetup();
        backend->confirmPsnRename(candidate);
        return;
    }
    if (setupPage == "signIn") {
        if (op == "browser") {
            auto url = backend->psnLoginUrl();
            QUrlQuery query(url);
            loginState = QUuid::createUuid().toString(QUuid::WithoutBraces);
            query.removeAllQueryItems("state");
            query.addQueryItem("state", loginState);
            url.setQuery(query);
            if (url.scheme() != "https" || !QDesktopServices::openUrl(url)) {
                loginState.clear();
                return setupMessage(tr("Couldn’t open your browser. Try again."));
            }
            return setupMessage(tr("Finish in your browser, then paste the final address below."));
        }
        if (op == "authorize") {
            const QUrl url(args["redirect"].toString().trimmed(), QUrl::StrictMode);
            if (!Valid::redirect(url, QUrl(QString::fromStdString(PSNAuth::REDIRECT_PAGE)), loginState))
                return setupMessage(tr("This link doesn’t match the current sign-in. Use the final address from the newest browser tab."));
            loginState.clear();
            signingIn = true;
            setupMessage(tr("Verifying your account…"), true);
            // Keep the account identifier and refresh credentials out of the
            // Swift model. Re-authentication must not silently change accounts.
            auto *request = new PSNAccountID(setupProfile, backend);
            request->requireAccount(setupProfile->GetPsnAccountId());
            backend->watchLogin(request);
            const int id = setupID;
            connect(request, &PSNAccountID::AccountIDResponse, this, [this, id] {
                if (!signingIn || id != setupID)
                    return;
                signingIn = false;
                backend->qmlSettings()->setRemotePlayAsk(false);
                finishSetup(tr("Signed in to PlayStation Network."));
            });
            connect(request, &PSNAccountID::AccountIDError, this, [this, id] {
                if (!signingIn || id != setupID)
                    return;
                signingIn = false;
                setupMessage(tr("Couldn’t verify this profile. Use the original account or switch profiles, then start again."));
            });
            request->GetPsnAccountId(QUrlQuery(url).queryItemValue("code", QUrl::FullyDecoded));
            return;
        }
    }
    const auto address = args["address"].toString().trimmed();
    if (setupPage == "manual" && op == "add" && (known || index == -1)) {
        if (!Valid::address(address))
            return setupMessage(tr("Enter a hostname or IP address without a port or URL scheme."));
        backend->addManualHost(index, address);
        return finishSetup(tr("Console address added."));
    }
    if (setupPage == "pair" && op == "autoPair" && automaticPairing && !backend->psnBusy()) {
        const auto &server = backend->regist_dialog_server;
        if (server.duid.isEmpty() || server.GetHostAddr() != setupAddress || server.registered)
            return setupMessage(tr("Choose the console again."));
        finishSetup();
        backend->autoRegister();
        return;
    }
    if (setupPage != "pair" || op != "pair")
        return setupMessage(tr("Check the form and try again."));
    const auto target = args["target"].toInt();
    const auto host = setupAddress.isEmpty() ? address : setupAddress;
    const auto consolePin = args["consolePin"].toString();
    if (!Valid::address(host) || !Valid::digits(pin, 8) || (!consolePin.isEmpty() && !Valid::digits(consolePin, 4))
        || (target != 800 && target != 900 && target != 1000 && target != 1000100))
        return setupMessage(tr("Check the address, eight-digit link code and optional four-digit PIN."));
    const auto account = args["saved"].toBool() ? setupProfile->GetPsnAccountId() : args["account"].toString().trimmed();
    const auto name = account.toUtf8();
    const auto bytes = host.toUtf8();
    ChiakiRegistInfo info{};
    info.host = bytes.constData();
    info.target = static_cast<ChiakiTarget>(target);
    info.broadcast = host == "255.255.255.255";
    info.pin = pin.toUInt();
    if (target == CHIAKI_TARGET_PS4_8) {
        if (args["saved"].toBool() || name.isEmpty() || name.size() > 16)
            return setupMessage(tr("Enter your PSN online ID."));
        info.psn_online_id = name.constData();
    } else {
        if (!Valid::account(account))
            return setupMessage(tr("Sign in to PSN or enter an eight-byte account ID encoded as Base64."));
        memcpy(info.psn_account_id, QByteArray::fromBase64(name).constData(), CHIAKI_PSN_ACCOUNT_ID_SIZE);
    }
    // No pairing logs. Keep the optional PIN as text to preserve leading zeroes.
    setupMessage(tr("Linking your console…"), true);
    pairing = new QmlRegist(info, 0, this);
    const auto id = setupID;
    connect(pairing, &QmlRegist::failed, this, [this, id] {
        if (id != setupID || setupPage != "pair")
            return;
        pairing = nullptr;
        setupMessage(tr("Pairing failed. Check the address and request a new code on the console."));
    });
    connect(pairing, &QmlRegist::success, this, [this, id, host, consolePin](RegisteredHost result) {
        if (id != setupID || setupPage != "pair" || !pairing)
            return;
        pairing = nullptr;
        if (!setupProfile || setupProfile != backend->macProfileSettings() || setupHosts != backend->qmlSettings()->registeredHosts()
            || setupProfile->GetRegisteredHostRegistered(result.GetServerMAC()))
            return finishSetup(tr("Pairing stopped to protect an existing registration or changed profile."));
        result.SetConsolePin(result, consolePin);
        setupProfile->AddRegisteredHost(result);
        const auto &source = backend->regist_dialog_server;
        if (setupAddress.isEmpty() || !source.discovered) {
            ManualHost manual = setupAddress.isEmpty() ? ManualHost() : source.manual_host;
            if (manual.GetHost().isEmpty())
                manual.SetHost(host);
            manual.Register(result);
            setupProfile->SetManualHost(manual);
        }
        finishSetup(tr("Console paired."));
    });
}
