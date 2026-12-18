// SPDX-License-Identifier: GPL-3.0-or-later
// Windows transport for command-line control: a per-user named pipe carrying
// one JSON request and one JSON reply per connection.
#include "app/RemoteControl.h"

#include "app/Application.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>

namespace app {

namespace {

QString serverName()
{
    QString user = qEnvironmentVariable("USERNAME");
    if (user.isEmpty())
        user = QStringLiteral("user");
    return QStringLiteral("CamTune-control-") + user;
}

constexpr int kTimeoutMs = 3000;

} // namespace

bool remoteInstanceRunning()
{
    QLocalSocket s;
    s.connectToServer(serverName());
    const bool ok = s.waitForConnected(500);
    s.abort();
    return ok;
}

RemoteReply remoteCall(const QString &method, const QVariantList &args)
{
    RemoteReply r;
    QLocalSocket s;
    s.connectToServer(serverName());
    if (!s.waitForConnected(kTimeoutMs)) {
        r.error = QStringLiteral("camtune is not reachable: %1").arg(s.errorString());
        return r;
    }
    QJsonObject req{{QStringLiteral("method"), method},
                    {QStringLiteral("args"), QJsonArray::fromVariantList(args)}};
    s.write(QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n');
    s.flush();
    QByteArray line;
    while (!line.endsWith('\n')) {
        if (!s.bytesAvailable() && !s.waitForReadyRead(kTimeoutMs))
            break;
        line += s.readAll();
    }
    const QJsonObject rep = QJsonDocument::fromJson(line).object();
    if (rep.isEmpty()) {
        r.error = QStringLiteral("camtune did not answer.");
        return r;
    }
    r.ok = rep.value(QStringLiteral("ok")).toBool();
    r.value = rep.value(QStringLiteral("value")).toVariant();
    r.error = rep.value(QStringLiteral("error")).toString();
    return r;
}

bool registerRemoteControl(Application *app)
{
    if (remoteInstanceRunning())
        return false;
    auto *server = new QLocalServer(app);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!server->listen(serverName())) {
        // A stale pipe name cannot block us on Windows; anything else means
        // another instance won the race.
        delete server;
        return !remoteInstanceRunning();
    }
    QObject::connect(server, &QLocalServer::newConnection, app, [server, app] {
        while (QLocalSocket *s = server->nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            QObject::connect(s, &QLocalSocket::readyRead, s, [s, app] {
                if (!s->canReadLine())
                    return;
                const QJsonObject req = QJsonDocument::fromJson(s->readLine()).object();
                const RemoteReply r = dispatchRemote(app, req.value(QStringLiteral("method")).toString(),
                                                     req.value(QStringLiteral("args")).toArray().toVariantList());
                QJsonObject rep{{QStringLiteral("ok"), r.ok},
                                {QStringLiteral("value"), QJsonValue::fromVariant(r.value)},
                                {QStringLiteral("error"), r.error}};
                s->write(QJsonDocument(rep).toJson(QJsonDocument::Compact) + '\n');
                s->flush();
                s->disconnectFromServer();
            });
        }
    });
    return true;
}

} // namespace app
