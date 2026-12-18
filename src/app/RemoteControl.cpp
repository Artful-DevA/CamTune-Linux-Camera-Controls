// SPDX-License-Identifier: GPL-3.0-or-later
#include "RemoteControl.h"

#include "Application.h"

#include <QTimer>

namespace app {

RemoteReply dispatchRemote(Application *app, const QString &m, const QVariantList &a)
{
    RemoteReply r;
    r.ok = true;
    auto arg = [&](int i) { return i < a.size() ? a.at(i) : QVariant(); };
    if (m == QLatin1String("ApplyPreset")) {
        r.value = app->applyPreset(arg(0).toString());
    } else if (m == QLatin1String("ListPresets")) {
        QStringList out;
        for (const auto &p : app->presets().presets())
            out << (p.shortcut ? QStringLiteral("%1\tCtrl+%2").arg(p.name).arg(p.shortcut) : p.name);
        r.value = out;
    } else if (m == QLatin1String("SetZoom")) {
        app->setZoom(arg(0).toDouble());
    } else if (m == QLatin1String("AdjustZoom")) {
        app->adjustZoom(arg(0).toDouble());
    } else if (m == QLatin1String("SetPan")) {
        app->setPan(arg(0).toDouble(), arg(1).toDouble());
    } else if (m == QLatin1String("ResetFraming")) {
        app->resetFraming();
    } else if (m == QLatin1String("SetVirtualCamera")) {
        app->controller().setVirtualCameraEnabled(arg(0).toBool());
    } else if (m == QLatin1String("ToggleVirtualCamera")) {
        app->controller().setVirtualCameraEnabled(!app->controller().output().enabled);
    } else if (m == QLatin1String("ShowWindow")) {
        app->showWindow();
    } else if (m == QLatin1String("Quit")) {
        // Reply to the caller before tearing down.
        QTimer::singleShot(0, app, [app] { app->quit(); });
    } else if (m == QLatin1String("Status")) {
        r.value = app->statusText();
    } else {
        r.ok = false;
        r.error = QStringLiteral("Unknown method %1").arg(m);
    }
    return r;
}

} // namespace app
