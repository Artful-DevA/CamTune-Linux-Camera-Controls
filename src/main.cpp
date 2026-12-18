// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/Application.h"
#include "app/PresetStore.h"
#include "app/RemoteControl.h"
#include "app/SystemIntegration.h"
#include "ui/Theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QProcess>
#include <QTimer>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
#include <functional>

namespace {

struct Commands {
    bool minimized = false;
    bool show = false;
    bool listPresets = false;
    bool status = false;
    bool quit = false;
    bool resetFraming = false;
    bool zoomIn = false, zoomOut = false;
    QString preset;
    QString zoom;
    QString pan;
    QString virtualCamera;

    bool remote() const
    {
        return show || listPresets || status || quit || resetFraming || zoomIn || zoomOut || !preset.isEmpty() ||
               !zoom.isEmpty() || !pan.isEmpty() || !virtualCamera.isEmpty();
    }
};

void out(const QString &s) { std::fprintf(stdout, "%s\n", s.toLocal8Bit().constData()); }
void err(const QString &s) { std::fprintf(stderr, "%s\n", s.toLocal8Bit().constData()); }

bool parsePan(const QString &s, double &x, double &y)
{
    const QStringList parts = s.split(QLatin1Char(','));
    if (parts.size() != 2)
        return false;
    bool ok1 = false, ok2 = false;
    x = parts[0].toDouble(&ok1);
    y = parts[1].toDouble(&ok2);
    return ok1 && ok2;
}

// Sends the commands to a running instance. Returns the process exit code.
int runRemote(const Commands &c)
{
    int rc = 0;
    auto call = [&](const QString &method, const QVariantList &args = {}) {
        app::RemoteReply r = app::remoteCall(method, args);
        if (!r.ok) {
            err(r.error);
            rc = 1;
        }
        return r;
    };
    if (c.listPresets) {
        app::RemoteReply r = call(QStringLiteral("ListPresets"));
        for (const QString &s : r.value.toStringList())
            out(s);
    }
    if (!c.preset.isEmpty()) {
        app::RemoteReply r = app::remoteCall(QStringLiteral("ApplyPreset"), {c.preset});
        if (!r.ok || !r.value.toBool()) {
            err(QStringLiteral("No preset named or numbered “%1”.").arg(c.preset));
            rc = 2;
        }
    }
    if (!c.zoom.isEmpty()) {
        bool ok = false;
        double z = c.zoom.toDouble(&ok);
        if (ok)
            call(QStringLiteral("SetZoom"), {z});
        else {
            err(QStringLiteral("Invalid zoom value."));
            rc = 2;
        }
    }
    if (c.zoomIn)
        call(QStringLiteral("AdjustZoom"), {0.1});
    if (c.zoomOut)
        call(QStringLiteral("AdjustZoom"), {-0.1});
    if (!c.pan.isEmpty()) {
        double x, y;
        if (parsePan(c.pan, x, y))
            call(QStringLiteral("SetPan"), {x, y});
        else {
            err(QStringLiteral("Pan must be given as X,Y with values from -1 to 1."));
            rc = 2;
        }
    }
    if (c.resetFraming)
        call(QStringLiteral("ResetFraming"));
    if (!c.virtualCamera.isEmpty()) {
        const QString v = c.virtualCamera.toLower();
        if (v == QStringLiteral("toggle"))
            call(QStringLiteral("ToggleVirtualCamera"));
        else if (v == QStringLiteral("on") || v == QStringLiteral("off"))
            call(QStringLiteral("SetVirtualCamera"), {v == QStringLiteral("on")});
        else {
            err(QStringLiteral("--virtual-camera expects on, off or toggle."));
            rc = 2;
        }
    }
    if (c.show)
        call(QStringLiteral("ShowWindow"));
    if (c.status) {
        app::RemoteReply r = call(QStringLiteral("Status"));
        if (r.ok)
            out(r.value.toString());
    }
    if (c.quit)
        call(QStringLiteral("Quit"));
    return rc;
}

bool instanceRunning() { return app::remoteInstanceRunning(); }

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication::setOrganizationName(QStringLiteral("CamTune"));
    QCoreApplication::setApplicationName(QStringLiteral("camtune"));
    QCoreApplication::setApplicationVersion(QStringLiteral(CAMTUNE_VERSION));

#ifdef _WIN32
    // A GUI program has no console: unless its output is redirected, print to
    // the console it was started from.
    const DWORD outType = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE));
    if (argc > 1 && (outType == FILE_TYPE_UNKNOWN || outType == FILE_TYPE_CHAR) &&
        AttachConsole(ATTACH_PARENT_PROCESS)) {
        std::freopen("CONOUT$", "w", stdout);
        std::freopen("CONOUT$", "w", stderr);
    }
#endif
    QStringList args;
    for (int i = 0; i < argc; ++i)
        args << QString::fromLocal8Bit(argv[i]);

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Webcam controls and low-latency virtual camera for video calls.\n"
                       "Without options, starts the application (or shows the running one).\n"
                       "Options that change settings are sent to the running instance."));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption minimizedOpt({QStringLiteral("minimized"), QStringLiteral("hidden")},
                                    QStringLiteral("Start hidden in the system tray."));
    QCommandLineOption presetOpt({QStringLiteral("p"), QStringLiteral("preset")},
                                 QStringLiteral("Apply a preset by name or number."), QStringLiteral("name|N"));
    QCommandLineOption listOpt(QStringLiteral("list-presets"), QStringLiteral("List presets."));
    QCommandLineOption zoomOpt(QStringLiteral("zoom"), QStringLiteral("Set digital zoom (1 to 8)."),
                               QStringLiteral("factor"));
    QCommandLineOption zoomInOpt(QStringLiteral("zoom-in"), QStringLiteral("Zoom in a step."));
    QCommandLineOption zoomOutOpt(QStringLiteral("zoom-out"), QStringLiteral("Zoom out a step."));
    QCommandLineOption panOpt(QStringLiteral("pan"), QStringLiteral("Set pan position, each -1 to 1."),
                              QStringLiteral("x,y"));
    QCommandLineOption resetOpt(QStringLiteral("reset-framing"), QStringLiteral("Reset zoom and pan."));
    QCommandLineOption vcamOpt(QStringLiteral("virtual-camera"), QStringLiteral("Turn the virtual camera on/off."),
                               QStringLiteral("on|off|toggle"));
    QCommandLineOption showOpt(QStringLiteral("show"), QStringLiteral("Show the window of the running instance."));
    QCommandLineOption statusOpt(QStringLiteral("status"), QStringLiteral("Print the running instance's status."));
    QCommandLineOption quitOpt(QStringLiteral("quit"), QStringLiteral("Quit the running instance."));
    QCommandLineOption guiStartOpt(QStringLiteral("gui-start"), QStringLiteral("internal"));
    guiStartOpt.setFlags(QCommandLineOption::HiddenFromHelp);
    for (auto *o : {&guiStartOpt, &minimizedOpt, &presetOpt, &listOpt, &zoomOpt, &zoomInOpt, &zoomOutOpt, &panOpt, &resetOpt,
                    &vcamOpt, &showOpt, &statusOpt, &quitOpt})
        parser.addOption(*o);

    if (!parser.parse(args)) {
        err(parser.errorText());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help")) || parser.isSet(QStringLiteral("version"))) {
        QCoreApplication core(argc, argv);
        parser.process(core); // prints and exits
        return 0;
    }

    Commands cmd;
    cmd.minimized = parser.isSet(minimizedOpt);
    cmd.show = parser.isSet(showOpt);
    cmd.listPresets = parser.isSet(listOpt);
    cmd.status = parser.isSet(statusOpt);
    cmd.quit = parser.isSet(quitOpt);
    cmd.resetFraming = parser.isSet(resetOpt);
    cmd.zoomIn = parser.isSet(zoomInOpt);
    cmd.zoomOut = parser.isSet(zoomOutOpt);
    cmd.preset = parser.value(presetOpt);
    cmd.zoom = parser.value(zoomOpt);
    cmd.pan = parser.value(panOpt);
    cmd.virtualCamera = parser.value(vcamOpt);

    // Command-line control of a running instance needs no GUI (and no display).
    // Each process creates exactly one application object: Qt's D-Bus support
    // does not survive a QCoreApplication being replaced by a QApplication.
    if (cmd.remote() && !parser.isSet(guiStartOpt)) {
        QCoreApplication core(argc, argv);
        if (instanceRunning())
            return runRemote(cmd);
        if (cmd.status || cmd.quit) {
            err(QStringLiteral("camtune is not running."));
            return 1;
        }
        if (cmd.listPresets) {
            app::PresetStore store;
            store.load();
            for (const auto &p : store.presets())
                out(p.shortcut ? QStringLiteral("%1\tCtrl+%2").arg(p.name).arg(p.shortcut) : p.name);
            if (cmd.preset.isEmpty() && cmd.zoom.isEmpty() && cmd.pan.isEmpty() && cmd.virtualCamera.isEmpty() &&
                !cmd.zoomIn && !cmd.zoomOut && !cmd.resetFraming && !cmd.show)
                return 0;
        }
        // Not running: start the application in a fresh process image, which
        // then applies the requested commands.
#ifdef _WIN32
        QStringList startArgs = args.mid(1);
        startArgs.prepend(QStringLiteral("--gui-start"));
        if (QProcess::startDetached(QCoreApplication::applicationFilePath(), startArgs))
            return 0;
        err(QStringLiteral("Could not start camtune."));
        return 1;
#else
        std::vector<char *> argvNew(argv, argv + argc);
        static char flag[] = "--gui-start";
        argvNew.insert(argvNew.begin() + 1, flag);
        argvNew.push_back(nullptr);
        execv("/proc/self/exe", argvNew.data());
        err(QStringLiteral("Could not start camtune: %1").arg(QString::fromLocal8Bit(std::strerror(errno))));
        return 1;
#endif
    }

    QApplication qapp(argc, argv);
    if (!parser.isSet(guiStartOpt) && instanceRunning()) {
        // Already running: bring the existing window forward instead.
        if (cmd.minimized)
            return 0;
        Commands c;
        c.show = true;
        return runRemote(c);
    }
    QApplication::setDesktopFileName(QStringLiteral("io.github.CamTune"));
    QApplication::setApplicationDisplayName(QStringLiteral("CamTune"));
    ui::theme::apply(qapp);
    QApplication::setQuitOnLastWindowClosed(false);

    app::migrateLegacyConfig();
    app::Application application;
    if (!application.registerRemoteControl()) {
        // Lost a start-up race with another instance: hand over to it.
        Commands c = cmd;
        if (!c.remote())
            c.show = true;
        return runRemote(c);
    }
    application.start(cmd.minimized);

    // Commands given while starting the app are applied once it is up.
    QTimer::singleShot(0, &application, [&application, cmd] {
        if (!cmd.preset.isEmpty() && !application.applyPreset(cmd.preset))
            err(QStringLiteral("No preset named or numbered “%1”.").arg(cmd.preset));
        bool ok = false;
        double z = cmd.zoom.toDouble(&ok);
        if (ok)
            application.setZoom(z);
        double x, y;
        if (!cmd.pan.isEmpty() && parsePan(cmd.pan, x, y))
            application.setPan(x, y);
        if (cmd.resetFraming)
            application.resetFraming();
        if (cmd.zoomIn)
            application.adjustZoom(0.1);
        if (cmd.zoomOut)
            application.adjustZoom(-0.1);
        const QString v = cmd.virtualCamera.toLower();
        if (v == QStringLiteral("on") || v == QStringLiteral("off"))
            application.controller().setVirtualCameraEnabled(v == QStringLiteral("on"));
        else if (v == QStringLiteral("toggle"))
            application.controller().setVirtualCameraEnabled(!application.controller().output().enabled);
    });
    return qapp.exec();
}
