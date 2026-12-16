// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

#include <QObject>
#include <QJsonObject>
#include <QTimer>
#include <QVariant>

class QmlBackend;
class QmlMainWindow;
class QGuiApplication;
class QKeyEvent;

class MacDashboard final : public QObject
{
public:
    MacDashboard(QmlMainWindow *window, QmlBackend *backend, QObject *root);
    ~MacDashboard() override;
    bool toggleMenu();
    bool handleKey(QKeyEvent *event);
    static int preview(QGuiApplication &app);

private:
    QmlMainWindow *window;
    QmlBackend *backend;
    QObject *root;
    void *shell = nullptr;
    QTimer updates, metrics;
    QVariantList lastHosts;
    int revision = 0;
    bool wakeFailed = false;
    bool settingsVisible = false;
    QString route() const;
    void refresh(const QString &notice = {});
    void sendMetrics();
    void dispatch(const QString &action, const QJsonObject &arguments);
    void send(const QJsonObject &data);
    void blockInput(bool block);
};
