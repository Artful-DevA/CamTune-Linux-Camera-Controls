// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QString>

namespace app {

// Watches logind's PrepareForSleep signal (Windows: power broadcasts) so the
// camera can be released before suspend and reopened cleanly after resume.
class SleepMonitor : public QObject {
    Q_OBJECT
public:
    explicit SleepMonitor(QObject *parent = nullptr);
    bool isConnected() const { return m_connected; }

Q_SIGNALS:
    void aboutToSleep();
    void resumed();

private Q_SLOTS:
    void onPrepareForSleep(bool sleeping);

private:
    bool m_connected = false;
#ifdef CAMTUNE_WINDOWS
    class Filter;
    Filter *m_filter = nullptr;

public:
    ~SleepMonitor() override;
#endif
};

namespace autostart {
bool isEnabled();
bool setEnabled(bool enabled, QString *error = nullptr);
} // namespace autostart

// One-time move of settings, presets and autostart from the app's previous
// name ("Camera Adjust", ~/.config/LinuxCameraAdjust).
void migrateLegacyConfig();

// Locates the privileged v4l2loopback setup helper.
QString setupHelperPath();

#ifdef CAMTUNE_WINDOWS
// Registers the bundled CamTune Camera DirectShow filter (asks for
// administrator rights). Returns false with a message on failure or cancel.
bool installVirtualCamera(QString *error);
#endif

} // namespace app
