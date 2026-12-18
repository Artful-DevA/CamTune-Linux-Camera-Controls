// SPDX-License-Identifier: GPL-3.0-or-later
#include "RemoteControl.h"

#include "Application.h"
#include "DBusService.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>

namespace app {

bool remoteInstanceRunning()
{
    auto bus = QDBusConnection::sessionBus();
    return bus.isConnected() && bus.interface()->isServiceRegistered(QString::fromLatin1(kDBusService));
}

RemoteReply remoteCall(const QString &method, const QVariantList &args)
{
    RemoteReply r;
    QDBusInterface iface(QString::fromLatin1(kDBusService), QString::fromLatin1(kDBusPath),
                         QString::fromLatin1(kDBusInterface));
    if (!iface.isValid()) {
        r.error = QStringLiteral("camtune is running but its D-Bus interface is not reachable.");
        return r;
    }
    const QDBusMessage m = iface.callWithArgumentList(QDBus::Block, method, args);
    if (m.type() == QDBusMessage::ErrorMessage) {
        r.error = m.errorMessage();
        return r;
    }
    r.ok = true;
    if (!m.arguments().isEmpty())
        r.value = m.arguments().first();
    return r;
}

bool registerRemoteControl(Application *app)
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return true; // no session bus: run without automation support
    if (!bus.registerService(QString::fromLatin1(kDBusService)))
        return false; // another instance owns the name
    new DBusAdaptor(app);
    bus.registerObject(QString::fromLatin1(kDBusPath), app);
    return true;
}

} // namespace app
