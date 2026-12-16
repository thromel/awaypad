//
// Based on script by grill2010
//

#ifndef PSNACCOUNTID_H
#define PSNACCOUNTID_H

#include "settings.h"
#include <QPointer>
#include "psncredentials.h"

#include <ostream>
#include <QNetworkReply>
#include <qobject.h>
#include <sstream>

#include "chiaki/log.h"

namespace PSNAuth {
    static QString CLIENT_ID = "ba495a24-818c-472b-b12d-ff231c1b5745";
    static QString CLIENT_SECRET = "mvaiZkRsAsI1IBkY";
    static const QString LOGIN_URL = QString(
                "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?service_entity=urn:service-entity:psn&response_type=code&client_id=%1&redirect_uri=https://remoteplay.dl.playstation.net/remoteplay/redirect&scope=psn:clientapp referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect sessionManager:remotePlaySession.system.update&request_locale=en_US&ui=pr&service_logo=ps&layout_type=popup&smcid=remoteplay&prompt=always&PlatformPrivacyWs1=minimal&")
            .arg(CLIENT_ID);
    static const QString TOKEN_URL = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token";
    static const std::string REDIRECT_PAGE = "https://remoteplay.dl.playstation.net/remoteplay/redirect";
}

class PSNAccountID : public QObject {
    Q_OBJECT

public:
    PSNAccountID(Settings *settings, QObject *parent = nullptr);


    void GetPsnAccountId(QString redirectCode);
    void cancel() { settings.clear(); }
    void requireAccount(const QString &account) { expectedAccount = account; }


signals:
    void AccountIDResponse(QString accountId);
    void AccountIDError(const QString& error);
    void Finished();

private:
    QString basicAuthHeader;
    QPointer<Settings> settings;
    QString expectedRefresh;
    QString expectedAccount;

    PsnCredentials::Tokens pending;

private slots:
    void handleAccessTokenResponse(const QString& url, const QJsonDocument& jsonDocument);

    void handleUserIDResponse(const QString& url, const QJsonDocument& jsonDocument);

    void handleErrorResponse(const QString& url, const QString& error, const QNetworkReply::NetworkError& err);
};

#endif //PSNACCOUNTID_H
