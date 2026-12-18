// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/GlobalShortcuts.h"

#include <QAbstractNativeEventFilter>
#include <QCoreApplication>

#include <windows.h>

namespace app {

namespace {
// Hotkey ids are offsets into m_ids; keep them clear of other users of the
// thread's hotkey range.
constexpr int kIdBase = 0x4C00;
} // namespace

class GlobalShortcuts::Filter : public QAbstractNativeEventFilter {
public:
    explicit Filter(GlobalShortcuts *owner) : m_owner(owner) {}
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *) override
    {
        if (type != "windows_generic_MSG")
            return false;
        const MSG *msg = static_cast<const MSG *>(message);
        if (msg->message != WM_HOTKEY)
            return false;
        const int i = int(msg->wParam) - kIdBase;
        if (i < 0 || i >= m_owner->m_ids.size())
            return false;
        Q_EMIT m_owner->activated(m_owner->m_ids.at(i));
        return true;
    }

private:
    GlobalShortcuts *m_owner;
};

GlobalShortcuts::GlobalShortcuts(QObject *parent) : QObject(parent) {}

GlobalShortcuts::~GlobalShortcuts() { disable(); }

void GlobalShortcuts::setStatus(const QString &s)
{
    m_status = s;
    Q_EMIT statusChanged();
}

void GlobalShortcuts::enable()
{
    m_wanted = true;
    if (!m_session.isEmpty())
        return;
    struct Key {
        QString id;
        UINT vk;
    };
    QList<Key> keys;
    for (int i = 1; i <= 9; ++i)
        keys.append({QStringLiteral("preset-%1").arg(i), UINT('0' + i)});
    keys.append({QStringLiteral("zoom-in"), VK_UP});
    keys.append({QStringLiteral("zoom-out"), VK_DOWN});
    keys.append({QStringLiteral("reset-framing"), UINT('0')});
    keys.append({QStringLiteral("toggle-virtual-camera"), UINT('V')});

    m_ids.clear();
    QStringList taken;
    for (const Key &k : keys) {
        const int id = kIdBase + int(m_ids.size());
        m_ids.append(k.id);
        if (!RegisterHotKey(nullptr, id, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, k.vk))
            taken << k.id;
    }
    if (!m_filter) {
        m_filter = new Filter(this);
        QCoreApplication::instance()->installNativeEventFilter(m_filter);
    }
    m_session = QStringLiteral("win32");
    if (taken.size() == keys.size())
        setStatus(tr("Global shortcuts could not be registered; another program uses Ctrl+Alt keys."));
    else if (!taken.isEmpty())
        setStatus(tr("Global shortcuts are active (Ctrl+Alt+1–9, Ctrl+Alt+Up/Down, Ctrl+Alt+0, Ctrl+Alt+V). "
                     "Some keys are used by another program: %1.")
                      .arg(taken.join(QStringLiteral(", "))));
    else
        setStatus(tr("Global shortcuts are active: Ctrl+Alt+1–9 apply presets, Ctrl+Alt+Up/Down zoom, "
                     "Ctrl+Alt+0 resets framing, Ctrl+Alt+V toggles the virtual camera."));
}

void GlobalShortcuts::disable()
{
    m_wanted = false;
    if (m_session.isEmpty())
        return;
    for (int i = 0; i < m_ids.size(); ++i)
        UnregisterHotKey(nullptr, kIdBase + i);
    if (m_filter) {
        if (auto *app = QCoreApplication::instance())
            app->removeNativeEventFilter(m_filter);
        delete m_filter;
        m_filter = nullptr;
    }
    m_session.clear();
    setStatus(tr("Global shortcuts are off."));
}

} // namespace app
