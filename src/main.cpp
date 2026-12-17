// core.h includes <windows.h> (through the directory watcher headers); its
// min/max macros would break Qt templates included after it (QRangeModel in
// the Quick UI bridges).
#define NOMINMAX

#include <QCommandLineParser>
#include <QMessageBox>
#include <QMessageLogContext>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTextStream>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSettings>
#include <QTimer>

#include <cstdlib>
#include <exception>
#include <memory>
#include <optional>

#include <windows.h>

#include "appservices.h"
#include "apptranslator.h"
#include "appversion.h"
#include "components/actionmanager/actionmanager.h"
#include "components/scriptmanager/scriptmanager.h"
#include "components/singleinstance/singleinstancechannel.h"
#include "core.h"
#include "gui/quick/quickuihost.h"
#include "settings.h"
#include "utils/cmdoptionsrunner.h"
#include "utils/startuptiming.h"

//------------------------------------------------------------------------------
// The "multiInstance" setting, read before the services exist (they are
// started only by the primary instance).
bool multiInstanceEnabled() {
  QSettings tempSettings(Settings::configDirPath() + "/" +
                             QCoreApplication::applicationName() + ".ini",
                         QSettings::IniFormat);
  return tempSettings.value("multiInstance", false).toBool();
}
//------------------------------------------------------------------------------
// Decides whether this process is the primary instance. A secondary instance
// hands its path to the running one and must exit: the returned value is its
// exit code. nullopt means this process is the primary instance and channel
// is already listening (early, so that a launch during the start of the
// services and the user interface is not missed).
// Appends one line to a launch log so a silent exit can be diagnosed from
// outside (the app may exit 0 while forwarding to the primary instance).
namespace {
void logLaunch(const QString &role, const QString &outcome) {
    const QString dir =
        QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    QFile f(dir + "/honeypix-launch.log");
    if (!f.open(QIODevice::Append | QIODevice::Text))
        return;
    QTextStream ts(&f);
    ts << QDateTime::currentDateTime().toString(
             QStringLiteral("yyyy-MM-dd hh:mm:ss.zzz")) << ' ' << role << ' ' << outcome
      << " exe=" << QCoreApplication::applicationFilePath()
      << " ver=" << qApp->applicationVersion() << '\n';
    }
}  // namespace

// A crash must leave a line in the launch log: otherwise a silent exit is
// indistinguishable from a failed start. Only kernel32/user32 calls are used
// here, because the CRT and Qt may be unusable inside a crash handler.
namespace {
wchar_t *crashTimestamp() {
    static wchar_t buffer[40];
    SYSTEMTIME now;
    GetLocalTime(&now);
    wsprintfW(buffer, L"\r\n%04d-%02d-%02d %02d:%02d:%02d.%03d ", now.wYear,
              now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
              now.wMilliseconds);
    return buffer;
}

void appendCrashLine(const wchar_t *text) {
    wchar_t path[MAX_PATH];
    const DWORD length = GetTempPathW(MAX_PATH, path);
    if (length == 0 || length + 24 >= MAX_PATH)
        return;
    lstrcatW(path, L"honeypix-launch.log");
    HANDLE file = CreateFileW(path, FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    DWORD written = 0;
    WriteFile(file, text, static_cast<DWORD>(lstrlenW(text) * sizeof(wchar_t)),
              &written, nullptr);
    CloseHandle(file);
}

[[noreturn]] void logTerminate() {
    wchar_t line[128];
    wsprintfW(line, L"%s[crash] std::terminate called\r\n", crashTimestamp());
    appendCrashLine(line);
    TerminateProcess(GetCurrentProcess(), EXIT_FAILURE);
}

LONG WINAPI logUnhandledException(EXCEPTION_POINTERS *info) {
    wchar_t line[192];
    const EXCEPTION_RECORD *record = info ? info->ExceptionRecord : nullptr;
    wsprintfW(line,
              L"%s[crash] unhandled exception code=0x%08X address=%p\r\n",
              crashTimestamp(),
              record ? static_cast<unsigned>(record->ExceptionCode) : 0u,
              record ? record->ExceptionAddress : nullptr);
    appendCrashLine(line);
    // Let Windows Error Reporting run as it would without a handler.
    return EXCEPTION_CONTINUE_SEARCH;
}
}  // namespace

namespace {
void logQtMessage(QtMsgType type, const QMessageLogContext &ctx, const QString &msg) {
    const QString dir =
        QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    QFile f(dir + "/honeypix-launch.log");
    if (!f.open(QIODevice::Append | QIODevice::Text))
        return;
    QTextStream ts(&f);
    ts << QDateTime::currentDateTime().toString(
             QStringLiteral("yyyy-MM-dd hh:mm:ss.zzz")) << " [qt]" << msg << '\n';
}
}  // namespace

std::optional<int> arbitrateInstances(SingleInstanceChannel &channel,
                                      const QStringList &positionalArguments) {
  switch (channel.claimRole()) {
  case RoleClaim::Failed:
    logLaunch(QStringLiteral("failed"), QStringLiteral("claim"));
    return EXIT_FAILURE;
  case RoleClaim::Secondary: {
    QString pathToSend;
    if (!positionalArguments.isEmpty())
      pathToSend = QFileInfo(positionalArguments.constFirst()).absoluteFilePath();
    const ForwardOutcome outcome = channel.forwardToPrimary(pathToSend);
    logLaunch(QStringLiteral("secondary"),
              outcome == ForwardOutcome::Delivered ||
              outcome == ForwardOutcome::DeliveredUnacknowledged
                  ? QStringLiteral("forwarded")
                  : outcome == ForwardOutcome::BecamePrimary
                        ? QStringLiteral("took-over")
                        : QStringLiteral("forward-failed"));
    switch (outcome) {
    case ForwardOutcome::Delivered:
    case ForwardOutcome::DeliveredUnacknowledged:
      return EXIT_SUCCESS;
    case ForwardOutcome::Failed:
      return EXIT_FAILURE;
    case ForwardOutcome::BecamePrimary:
      break;
    }
    break;
  }
  case RoleClaim::Primary:
    break;
  }
  logLaunch(QStringLiteral("primary"), QStringLiteral("listen"));

  if (!channel.listen())
    return EXIT_FAILURE;
  return std::nullopt;
}
//------------------------------------------------------------------------------
// Runs Core over the user interface until the application exits: opens the
// command-line path (or the default path), answers the paths sent by
// secondary instances through channel (nullptr in multi-instance mode; a
// listening channel otherwise) and shows the window.
int runCore(QGuiApplication &app, const UiPorts &ports,
            SingleInstanceChannel *channel, const QStringList &paths) {
  QObject::connect(
      &ports.events, &UiEvents::documentRenderingSettled, &ports.events,
      []() { logStartupMilestone(u"first document rendering settled"); },
      Qt::SingleShotConnection);

  Core core(ports);
  if (channel) {
    QObject::connect(channel, &SingleInstanceChannel::pathReceived, &core,
                     [&core](const QString &path) { core.raiseWindow(path); });
  }

  const bool initialPathLoaded = !paths.isEmpty() ? core.loadPath(paths.constFirst())
                                                  : core.loadDefaultPath();

  core.showGui();
  if (!initialPathLoaded)
    core.onInitialPathFailed();
  // Paths that secondary instances sent while the application was starting
  // are handled by the event loop, after the initial path.
  if (channel) {
    QMetaObject::invokeMethod(channel, &SingleInstanceChannel::drainPendingPaths,
                              Qt::QueuedConnection);
  }
  return app.exec();
}
//------------------------------------------------------------------------------
int main(int argc, char *argv[]) {
  // Held until the process exits: the uninstaller offers to close Honeypix
  // while it exists (AppRunningMutex in honeypix.iss) instead of leaving the
  // loaded DLLs behind.
  CreateMutexW(nullptr, FALSE, L"HoneypixRunning");

  // A hard crash must not be silent: log it before Windows Error Reporting.
  SetUnhandledExceptionFilter(logUnhandledException);
  std::set_terminate(logTerminate);

  // force some env variables
  qputenv("QT_PLUGIN_PATH", "");

  QGuiApplication a(argc, argv);
  qInstallMessageHandler(logQtMessage);

  QCoreApplication::setLibraryPaths(QStringList()
                                    << QCoreApplication::applicationDirPath());

  // Declared after the QGuiApplication so it is destroyed first, while the
  // event loop objects still exist. Engaged only on the paths that need the
  // services.
  std::optional<AppServices> services;
  const auto startServices = [&services](AppServices::Scope scope) {
    services.emplace(scope);
  };

  QCoreApplication::setOrganizationName("Honeypix");
  QCoreApplication::setOrganizationDomain(
      "github.com/Lentica/Honeypix");
  QCoreApplication::setApplicationName("Honeypix");
  QCoreApplication::setApplicationVersion(appVersion.toString());

  // use custom types in signals
  qRegisterMetaType<Script>("Script");
  qRegisterMetaType<std::shared_ptr<Image>>("std::shared_ptr<Image>");
  qRegisterMetaType<std::shared_ptr<Thumbnail>>("std::shared_ptr<Thumbnail>");


  // parse args
  // ------------------------------------------------------------------
  QCommandLineParser parser;
  QString appDescription =
      qApp->applicationName() + " - Fast and configurable image viewer.";
  appDescription.append("\nVersion: " + qApp->applicationVersion());
  appDescription.append("\nLicense: GNU GPLv3");
  parser.setApplicationDescription(appDescription);
  parser.addHelpOption();
  parser.addVersionOption();
  parser.addPositionalArgument(
      "path", QCoreApplication::translate("main", "File or directory path."));
  parser.addOptions({
      {"gen-thumbs",
       QCoreApplication::translate("main",
                                   "Generate all thumbnails for directory."),
       QCoreApplication::translate("main", "directory-path")},
      {"gen-thumbs-size",
       QCoreApplication::translate(
           "main", "Thumbnail size. Current size is used if not specified."),
       QCoreApplication::translate("main", "thumbnail-size")},
      {"build-options",
       QCoreApplication::translate("main", "Show build options.")},
  });
  parser.process(a);

  int exitCode = 0;
  if (parser.isSet("build-options")) {
    CmdOptionsRunner r;
    QTimer::singleShot(0, &r, &CmdOptionsRunner::showBuildOptions);
    exitCode = a.exec();
  } else if (parser.isSet("gen-thumbs")) {
    startServices(AppServices::Scope::SettingsOnly);

    int size = settings->folderViewIconSize();
    if (parser.isSet("gen-thumbs-size"))
      size = parser.value("gen-thumbs-size").toInt();

    CmdOptionsRunner r;
    QTimer::singleShot(0, &r,
                       [&r, path = parser.value("gen-thumbs"), size] { r.generateThumbs(path, size); });
    exitCode = a.exec();
  } else {
    // Primary or secondary instance: a second launch hands its path to the
    // running instance, which raises its window.
    std::optional<SingleInstanceChannel> channel;
    if (!multiInstanceEnabled()) {
      channel.emplace(SingleInstanceChannel::serverNameFor(
        QDir::tempPath() + QCoreApplication::applicationName() +
        QCoreApplication::applicationVersion()));
      if (const std::optional<int> secondaryExitCode =
              arbitrateInstances(*channel, parser.positionalArguments())) {
        return *secondaryExitCode;
      }
    }

    // Primary instance, initialize all services
    startServices(AppServices::Scope::All);

    // Closing the window may only suspend to standby; the exit action quits.
    QGuiApplication::setQuitOnLastWindowClosed(false);
    // Installed before the user interface is built so that its strings are
    // translated; destroyed last, after the UI and Core.
    AppTranslator translator;
    SingleInstanceChannel *channelPtr = channel ? &*channel : nullptr;
    QuickUiHost quickUi(*settings, *actionManager, *scriptManager);
    const bool uiStarted = quickUi.start();
    logLaunch(QStringLiteral("primary"),
              uiStarted ? QStringLiteral("ui-ports-ready")
                        : QStringLiteral("ui-start-failed"));
    if (!uiStarted) {
      QMessageBox::critical(nullptr, QStringLiteral("Honeypix"),
          QStringLiteral("The window failed to initialize.\r\n\r\n"
          "See %TEMP%/honeypix-launch.log for details."));
      return EXIT_FAILURE;
    }
    const std::optional<UiPorts> ports = quickUi.ports();
    exitCode = ports ? runCore(a, *ports, channelPtr, parser.positionalArguments())
                     : EXIT_FAILURE;
  }

  return exitCode;
}
