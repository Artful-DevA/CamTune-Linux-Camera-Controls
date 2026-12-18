// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QVariant>
#include <QVariantList>

namespace app {

class Application;

// Command-line control of a running instance (`camtune --preset 2`). Uses the
// session D-Bus on Linux and a per-user named pipe on Windows. Method names
// are those of the io.github.CamTune1 D-Bus interface.
struct RemoteReply {
    bool ok = false;
    QVariant value;
    QString error;
};

bool remoteInstanceRunning();
RemoteReply remoteCall(const QString &method, const QVariantList &args = {});

// Publishes the interface for `app`. Returns false when another instance
// already owns it.
bool registerRemoteControl(Application *app);

// Runs one interface method on `app` (shared by the transports).
RemoteReply dispatchRemote(Application *app, const QString &method, const QVariantList &args);

} // namespace app
