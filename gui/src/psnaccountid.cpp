#include "psnaccountid.h"
#include "jsonrequester.h"

#include <qjsonobject.h>
#include <QObject>
#include <QUrl>
PSNAccountID::PSNAccountID(Settings *settings, QObject *parent)
    : QObject(parent)
    , settings(settings)
    , expectedRefresh(settings->GetPsnRefreshToken())
{
    basicAuthHeader = JsonRequester::generateBasicAuthHeader(PSNAuth::CLIENT_ID, PSNAuth::CLIENT_SECRET);
}

void PSNAccountID::GetPsnAccountId(QString redirectCode) {
    QString body = QString("grant_type=authorization_code&code=%1&scope=psn:clientapp referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect sessionManager:remotePlaySession.system.update&redirect_uri=https://remoteplay.dl.playstation.net/remoteplay/redirect&").arg(QString::fromLatin1(QUrl::toPercentEncoding(redirectCode)));
    JsonRequester* requester = new JsonRequester(this);
    connect(requester, &JsonRequester::requestFinished, this, &PSNAccountID::handleAccessTokenResponse);
    connect(requester, &JsonRequester::requestError, this, &PSNAccountID::handleErrorResponse);
    requester->makePostRequest(PSNAuth::TOKEN_URL, basicAuthHeader, "application/x-www-form-urlencoded", std::move(body));
}

void PSNAccountID::handleAccessTokenResponse(const QString&, const QJsonDocument& response) {
    const auto now = QDateTime::currentDateTime();
    pending = PsnCredentials::parse(response.object(), now);
    if (!settings || !pending.valid(now)) {
        emit AccountIDError(tr("PSN returned incomplete token information."));
        emit Finished();
        return;
    }

    // Keep the old credentials intact until the second request has succeeded.
    const QString accountInfoUrl = PSNAuth::TOKEN_URL + "/" + QUrl::toPercentEncoding(pending.access);
    auto *requester = new JsonRequester(this);
    connect(requester, &JsonRequester::requestFinished, this, &PSNAccountID::handleUserIDResponse);
    connect(requester, &JsonRequester::requestError, this, &PSNAccountID::handleErrorResponse);
    requester->makeGetRequest(accountInfoUrl, basicAuthHeader, "application/json");
}

void PSNAccountID::handleUserIDResponse(const QString&, const QJsonDocument& response) {
    const auto account = PsnCredentials::account(response.object());
    if (!expectedAccount.isEmpty() && !account.isEmpty() && account != expectedAccount.toLatin1()) {
        emit AccountIDError(tr("This account belongs in a different profile. Switch profiles and sign in again."));
    } else if (account.isEmpty() || !pending.save(settings.data(), expectedRefresh, QDateTime::currentDateTime())) {
        emit AccountIDError(tr("Could not verify this PSN account. Please try signing in again."));
    } else {
        settings->SetPsnAccountId(account);
        emit AccountIDResponse(account);
    }
    emit Finished();
}

void PSNAccountID::handleErrorResponse(const QString&, const QString&, const QNetworkReply::NetworkError& err) {
    // Both the URL and Qt's error string may contain the access token.
    emit AccountIDError(err == QNetworkReply::OperationCanceledError || err == QNetworkReply::TimeoutError
        ? tr("PSN account lookup timed out. Please retry.")
        : tr("PSN account lookup failed (network error %1).").arg(int(err)));
    emit Finished();
}
