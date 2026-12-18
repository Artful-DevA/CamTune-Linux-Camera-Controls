// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/SystemIntegration.h"

#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

#include <windows.h>
#include <shellapi.h>

namespace app {

class SleepMonitor::Filter : public QAbstractNativeEventFilter {
public:
    explicit Filter(SleepMonitor *owner) : m_owner(owner) {}
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *) override
    {
        if (type != "windows_generic_MSG")
            return false;
        const MSG *msg = static_cast<const MSG *>(message);
        if (msg->message != WM_POWERBROADCAST)
            return false;
        if (msg->wParam == PBT_APMSUSPEND && !m_asleep) {
            m_asleep = true;
            Q_EMIT m_owner->aboutToSleep();
        } else if ((msg->wParam == PBT_APMRESUMEAUTOMATIC || msg->wParam == PBT_APMRESUMESUSPEND) && m_asleep) {
            m_asleep = false;
            Q_EMIT m_owner->resumed();
        }
        return false;
    }

private:
    SleepMonitor *m_owner;
    bool m_asleep = false;
};

SleepMonitor::SleepMonitor(QObject *parent) : QObject(parent)
{
    m_filter = new Filter(this);
    QCoreApplication::instance()->installNativeEventFilter(m_filter);
    m_connected = true;
}

SleepMonitor::~SleepMonitor()
{
    if (auto *app = QCoreApplication::instance())
        app->removeNativeEventFilter(m_filter);
    delete m_filter;
}

void SleepMonitor::onPrepareForSleep(bool sleeping)
{
    if (sleeping)
        Q_EMIT aboutToSleep();
    else
        Q_EMIT resumed();
}

namespace autostart {

static const QString kRunKey = QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run");
static const QString kValue = QStringLiteral("CamTune");

bool isEnabled()
{
    QSettings run(kRunKey, QSettings::NativeFormat);
    return run.contains(kValue);
}

bool setEnabled(bool enabled, QString *error)
{
    QSettings run(kRunKey, QSettings::NativeFormat);
    if (enabled)
        run.setValue(kValue, QStringLiteral("\"%1\" --minimized")
                                 .arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
    else
        run.remove(kValue);
    run.sync();
    if (run.status() != QSettings::NoError) {
        if (error)
            *error = QObject::tr("Could not change the Windows startup entry.");
        return false;
    }
    return true;
}

} // namespace autostart

void migrateLegacyConfig() {}

QString setupHelperPath() { return {}; }

bool installVirtualCamera(QString *error)
{
    const QString dll = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("camtune-vcam.dll"));
    if (!QFileInfo::exists(dll)) {
        if (error)
            *error = QObject::tr("camtune-vcam.dll is missing from %1. Reinstall CamTune.")
                         .arg(QDir::toNativeSeparators(QCoreApplication::applicationDirPath()));
        return false;
    }
    const std::wstring params = L"/s \"" + QDir::toNativeSeparators(dll).toStdWString() + L"\"";
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOCLOSEPROCESS;
    info.lpVerb = L"runas";
    info.lpFile = L"regsvr32.exe";
    info.lpParameters = params.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info) || !info.hProcess) {
        if (error)
            *error = GetLastError() == ERROR_CANCELLED
                         ? QObject::tr("Cancelled. Administrator rights are needed to install the virtual camera.")
                         : QObject::tr("Could not start regsvr32.");
        return false;
    }
    WaitForSingleObject(info.hProcess, 60000);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    if (code != 0) {
        if (error)
            *error = QObject::tr("Registering the virtual camera failed (code %1).").arg(code);
        return false;
    }
    return true;
}

} // namespace app
