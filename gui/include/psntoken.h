#ifndef PSNTOKEN_H
#define PSNTOKEN_H

#include "settings.h"
#include <QPointer>
#include "psncredentials.h"
#include "chiaki/log.h"

#include <ostream>
#include <QNetworkReply>
#include <qobject.h>
#include <sstream>

class PSNToken : public QObject {
    Q_OBJECT

public:
    PSNToken(Settings *settings, QObject* parent = nullptr);
    void InitPsnToken(QString redirectCode);
    void RefreshPsnToken(QString refreshToken);
    void cancel() { settings.clear(); }

signals:
    void PSNTokenSuccess();
    void PSNTokenError(const QString error);
    void UnauthorizedError();
    void Finished();

private:
    QString basicAuthHeader;
    QPointer<Settings> settings;
    QString expectedRefresh;

private slots:
    void handleAccessTokenResponse(const QString& url, const QJsonDocument& jsonDocument);
    void handleErrorResponse(const QString& url, const QString& error, const QNetworkReply::NetworkError& err);
};

#endif //PSNTOKEN_H