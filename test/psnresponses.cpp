// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "jsonrequester.h"
#include "psnaccountid.h"
#include "psntoken.h"

#include <QCoreApplication>
#include <QJsonObject>
#include <QTemporaryDir>

#include <cstdio>
#include <cstdlib>

static int writes = 0;
static int lookups = 0;

static void check(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "PSN response test failed: %s\n", what);
        std::exit(EXIT_FAILURE);
    }
}

// Link the real response handlers without settings.cpp or jsonrequester.cpp.
// No native preferences, network manager, or real credentials are involved.
Settings::Settings(const QString &dir, QObject *parent)
    : QObject(parent), settings(dir + "/profile.ini", QSettings::IniFormat),
      default_settings(dir + "/defaults.ini", QSettings::IniFormat),
      placebo_settings(dir + "/renderer.ini", QSettings::IniFormat)
{}

QString Settings::GetPsnRefreshToken() const { return QStringLiteral("previous"); }
void Settings::SetPsnAuthToken(QString) { ++writes; }
void Settings::SetPsnRefreshToken(QString) { ++writes; }
void Settings::SetPsnAuthTokenExpiry(QString) { ++writes; }
void Settings::SetPsnAccountId(QString) { ++writes; }

JsonRequester::JsonRequester(QObject *parent) : QObject(parent), networkManager(nullptr) {}
QString JsonRequester::generateBasicAuthHeader(QString, QString) { return {}; }
void JsonRequester::makePostRequest(const QString &, const QString &, QString, QString) { std::abort(); }
void JsonRequester::makeGetRequest(const QString &, const QString &, QString) { ++lookups; }
void JsonRequester::onRequestFinished(QNetworkReply *) { std::abort(); }

// Simulate a response already queued on the GUI thread when cancellation
// revokes write access. Deliver it before the requester would be destroyed.
template<class Request>
static void respond(Request &request, const char *slot, const QJsonObject &body, bool cancel = false)
{
    const QString url;
    const QJsonDocument reply(body);
    check(QMetaObject::invokeMethod(&request, slot, Qt::QueuedConnection,
                                   Q_ARG(QString, url), Q_ARG(QJsonDocument, reply)), "queue response");
    if (cancel)
        request.cancel();
    QCoreApplication::sendPostedEvents(&request, QEvent::MetaCall);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    check(tmp.isValid(), "temporary stores");
    Settings profile(tmp.path());
    const QJsonObject access{{"access_token", "sample"}, {"refresh_token", "replacement"}, {"expires_in", 3600}};
    const QJsonObject account{{"user_id", "1"}};

    PSNToken canceledRefresh(&profile);
    respond(canceledRefresh, "handleAccessTokenResponse", access, true);
    check(!writes, "late refresh cannot write");

    PSNAccountID canceledLogin(&profile);
    respond(canceledLogin, "handleAccessTokenResponse", access, true);
    check(!writes && !lookups, "canceled login cannot start account lookup");

    PSNAccountID canceledLookup(&profile);
    respond(canceledLookup, "handleAccessTokenResponse", access);
    check(!writes && lookups == 1, "tokens staged until account verified");
    respond(canceledLookup, "handleUserIDResponse", account, true);
    check(!writes, "late account response cannot write");

    PSNAccountID invalidAccount(&profile);
    respond(invalidAccount, "handleAccessTokenResponse", access);
    respond(invalidAccount, "handleUserIDResponse", {});
    check(!writes, "invalid account leaves old credentials intact");

    PSNAccountID differentAccount(&profile);
    differentAccount.requireAccount(PsnCredentials::account({{"user_id", "2"}}));
    respond(differentAccount, "handleAccessTokenResponse", access);
    respond(differentAccount, "handleUserIDResponse", account);
    check(!writes, "another account cannot replace this profile's credentials");

    PSNAccountID login(&profile);
    login.requireAccount(PsnCredentials::account(account));
    respond(login, "handleAccessTokenResponse", access);
    respond(login, "handleUserIDResponse", account);
    check(writes == 4 && lookups == 4, "verified login saves all fields");

    PSNToken refresh(&profile);
    respond(refresh, "handleAccessTokenResponse", access);
    check(writes == 7, "active refresh saves tokens and expiry");
    return EXIT_SUCCESS;
}
