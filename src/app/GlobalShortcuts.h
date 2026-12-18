// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#ifndef CAMTUNE_WINDOWS
#include <QDBusObjectPath>
#endif
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace app {

// System-wide shortcuts through the XDG desktop portal (works on Wayland, e.g.
// KDE Plasma and GNOME 48+, and on X11 desktops running the portal). The
// desktop asks the user to confirm or change the key bindings.
//
// Where the portal is unavailable, the same actions can be bound to commands
// such as `camtune --preset 2` in the desktop's keyboard settings.
//
// On Windows the same default keys are registered with RegisterHotKey.
class GlobalShortcuts : public QObject {
    Q_OBJECT
public:
    explicit GlobalShortcuts(QObject *parent = nullptr);
#ifdef CAMTUNE_WINDOWS
    ~GlobalShortcuts() override;
#endif

    void enable();
    void disable();
    bool isActive() const { return !m_session.isEmpty(); }
    QString statusText() const { return m_status; }

Q_SIGNALS:
    void activated(const QString &id);
    void statusChanged();

#ifdef CAMTUNE_WINDOWS
private:
    class Filter;
    Filter *m_filter = nullptr;
    QStringList m_ids;
#else
private Q_SLOTS:
    void onCreateSessionResponse(uint response, const QVariantMap &results);
    void onBindResponse(uint response, const QVariantMap &results);
    void onActivated(const QDBusObjectPath &session, const QString &id, qulonglong timestamp,
                     const QVariantMap &options);

private:
    QString requestPath(const QString &token) const;
    void bind();
#endif
    void setStatus(const QString &s);

    QString m_session;
    QString m_status;
    bool m_wanted = false;
};

} // namespace app
