#include "psntoken.h"
#include "psnaccountid.h"
#include <qjsonobject.h>
#include "jsonrequester.h"

#include <QObject>
#include <QDateTime>
#include <QUrl>

PSNToken::PSNToken(Settings *settings, QObject *parent)
    : QObject(parent)
    , settings(settings)
    , expectedRefresh(settings->GetPsnRefreshToken())
{
    basicAuthHeader = JsonRequester::generateBasicAuthHeader(PSNAuth::CLIENT_ID, PSNAuth::CLIENT_SECRET);
}

void PSNToken::InitPsnToken(QString redirectCode) {
    QString body = QString("grant_type=authorization_code&code=%1&scope=psn:clientapp referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect sessionManager:remotePlaySession.system.update&redirect_uri=https://remoteplay.dl.playstation.net/remoteplay/redirect&").arg(QString::fromLatin1(QUrl::toPercentEncoding(redirectCode)));
    JsonRequester* requester = new JsonRequester(this);
    connect(requester, &JsonRequester::requestFinished, this, &PSNToken::handleAccessTokenResponse);
    connect(requester, &JsonRequester::requestError, this, &PSNToken::handleErrorResponse);
    requester->makePostRequest(PSNAuth::TOKEN_URL, basicAuthHeader, "application/x-www-form-urlencoded", std::move(body));
}

void PSNToken::RefreshPsnToken(QString refreshToken) {
    QString body = QString("grant_type=refresh_token&refresh_token=%1&scope=psn:clientapp referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect sessionManager:remotePlaySession.system.update&redirect_uri=https://remoteplay.dl.playstation.net/remoteplay/redirect&").arg(QString::fromLatin1(QUrl::toPercentEncoding(refreshToken)));
    JsonRequester* requester = new JsonRequester(this);
    connect(requester, &JsonRequester::requestFinished, this, &PSNToken::handleAccessTokenResponse);
    connect(requester, &JsonRequester::requestError, this, &PSNToken::handleErrorResponse);
    requester->makePostRequest(PSNAuth::TOKEN_URL, basicAuthHeader, "application/x-www-form-urlencoded", std::move(body));
}

void PSNToken::handleAccessTokenResponse(const QString&, const QJsonDocument& response) {
    const auto now = QDateTime::currentDateTime();
    const auto tokens = PsnCredentials::parse(response.object(), now);
    if (tokens.save(settings.data(), expectedRefresh, now))
        emit PSNTokenSuccess();
    else
        emit PSNTokenError(tr("Incomplete or outdated PSN token response. Please retry."));
    emit Finished();
}

void PSNToken::handleErrorResponse(const QString&, const QString&, const QNetworkReply::NetworkError& err) {
    emit PSNTokenError(err == QNetworkReply::OperationCanceledError || err == QNetworkReply::TimeoutError
        ? tr("PSN token request timed out. Please retry.")
        : tr("PSN token request failed (network error %1).").arg(int(err)));
    if (err == QNetworkReply::ProtocolInvalidOperationError || err == QNetworkReply::AuthenticationRequiredError)
        emit UnauthorizedError();
    emit Finished();
}
