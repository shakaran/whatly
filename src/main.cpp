#include <qtwebenginecoreglobal.h>
#include <QWebEngineView>
#include <QApplication>
#include <QFont>
#include <QSocketNotifier>

#include "accessibility.h"
#include "portable.h"
#include "safemode.h"
#include "customtitlebar.h"
#include "performance.h"
#include "networkproxy.h"
#include "utils.h"
#ifdef Q_OS_UNIX
#include <csignal>
#include <sys/socket.h>
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
// Both defines before the include, as lock.cpp already does: windows.h defines
// min() and max() as macros, and every Qt header included after it that writes
// std::max(...) — QtQml's qjslist.h among them, reached from this file through
// WebEngine — is then handed a mangled token and fails to compile. The MSVC
// build broke on exactly that, in a header nobody here wrote.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h> // OpenProcess, for the restart handshake below
#endif
#include <QDebug>
#include <QThread>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <atomic>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QLocale>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>
#include <QTranslator>
#include <QtWidgets>
#include <QtWebEngineCore>

#include "common.h"
#include "appprofile.h"
#include "debuglog.h"
#include "def.h"
#include "dictionaries.h"
#include "dictionarybootstrap.h"
#include "mainwindow.h"
#include "autoreply.h"
#include "cloudapi.h"
#include "localapi.h"
#include "mcpserver.h"
#include "cloudwebhook.h"
#include "messaging.h"
#include "messagetemplates.h"
#include "settingsmanager.h"
#include "sessionbackup.h"
#include "webengineprofilemanager.h"
#include <singleapplication.h>

static bool copyDirRecursively(const QString &from, const QString &to) {
  QDir src(from);
  if (!src.exists())
    return false;
  if (!QDir().mkpath(to))
    return false;

  const auto entries = src.entryInfoList(
      QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
  for (const QFileInfo &entry : entries) {
    const QString target = to + QLatin1Char('/') + entry.fileName();
    if (entry.isDir())
      copyDirRecursively(entry.absoluteFilePath(), target);
    else if (!QFile::exists(target))
      QFile::copy(entry.absoluteFilePath(), target);
  }
  return true;
}

// Upstream stored user data under the "org.keshavnrj.ubuntu" organisation; this
// fork uses "shakaran", which moves every QStandardPaths location — including
// the WebEngine profile that holds the logged-in WhatsApp session. Copy the
// legacy directories over on first run so existing installs keep their settings
// and stay linked instead of being silently logged out. The originals are left
// untouched (copied, not moved), so an older build still works.
static void migrateLegacyUserData() {
  const QString legacyOrg = QStringLiteral("org.keshavnrj.ubuntu");
  const QString currentOrg = QApplication::organizationName();
  if (currentOrg.isEmpty() || currentOrg == legacyOrg)
    return;

  const auto migrate = [&](QStandardPaths::StandardLocation location) {
    const QString base = QStandardPaths::writableLocation(location);
    if (base.isEmpty())
      return;
    const QString legacy = base + QLatin1Char('/') + legacyOrg;
    const QString current = base + QLatin1Char('/') + currentOrg;
    // Already migrated (or a fresh install), or nothing to carry over.
    if (QDir(current).exists() || !QDir(legacy).exists())
      return;
    qInfo() << "Migrating legacy user data:" << legacy << "->" << current;
    copyDirRecursively(legacy, current);
  };

  migrate(QStandardPaths::GenericConfigLocation); // settings
  migrate(QStandardPaths::GenericDataLocation);   // WebEngine profile / session
}

// Copy one application's user data to another within the current organisation —
// the settings file(s) and the WebEngine profile directory that holds the
// WhatsApp session. Used to bridge the WhatSie → whatly rename: the app name is
// the leaf of every QStandardPaths location, so without this the new name would
// come up with empty settings and logged out. Copied, never moved, and an
// existing file at the destination is left untouched, so it is safe to run more
// than once and an older build still works from the originals.
//
// Returns a description of each copy for reporting; with dryRun the copies are
// only described, not performed (what --migrate-from --dry-run previews).
static QStringList migrateApp(const QString &oldApp, const QString &newApp,
                              bool dryRun) {
  QStringList report;
  const QString org = QApplication::organizationName();
  if (oldApp.isEmpty() || newApp.isEmpty() || oldApp == newApp || org.isEmpty())
    return report;

  // Settings are one file per account: <config>/<org>/<app>.conf, with a
  // "-<suffix>" before the extension for named accounts. Rename the app prefix
  // on each, so WhatSie.conf → whatly.conf and WhatSie-work.conf → whatly-work.conf.
  const QString cfgDir =
      QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
      QLatin1Char('/') + org;
  QDir cd(cfgDir);
  if (cd.exists()) {
    const QStringList confs =
        cd.entryList({oldApp + QStringLiteral("*.conf")}, QDir::Files);
    for (const QString &f : confs) {
      const QString target = newApp + f.mid(oldApp.length());
      if (!cd.exists(f) || cd.exists(target))
        continue; // never overwrite an existing new-layout file
      report << cd.filePath(f) + QStringLiteral(" → ") + cd.filePath(target);
      if (!dryRun)
        QFile::copy(cd.filePath(f), cd.filePath(target));
    }
  }

  // The profile — session, local storage, cache metadata — is a directory:
  // <data>/<org>/<app>. A single copy carries every account nested inside it.
  const QString dataDir =
      QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
      QLatin1Char('/') + org;
  const QString oldData = dataDir + QLatin1Char('/') + oldApp;
  const QString newData = dataDir + QLatin1Char('/') + newApp;
  if (QDir(oldData).exists() && !QDir(newData).exists()) {
    report << oldData + QStringLiteral(" → ") + newData;
    if (!dryRun)
      copyDirRecursively(oldData, newData);
  }
  return report;
}

// The automatic first-run bridge for the WhatSie → whatly rename.
static void migrateAppRename() {
  const QStringList done =
      migrateApp(QStringLiteral("WhatSie"), QApplication::applicationName(),
                 /*dryRun=*/false);
  for (const QString &line : done)
    qInfo() << "Migrating user data:" << line;
}

// The optional manual migration flag, handled here — early, before anything
// reads or writes settings — so --dry-run genuinely touches nothing and a real
// run is not pre-empted by the automatic first-run copy. Returns an exit code
// when the flag was given (the app should stop after), or -1 to carry on.
//   whatly --migrate-from=whatsie            copy the old install's data in
//   whatly --migrate-from=whatsie --dry-run  show what that would copy
static int runCliMigration(int argc, char *argv[]) {
  bool requested = false, dryRun = false;
  QString from = QStringLiteral("whatsie");
  for (int i = 1; i < argc; ++i) {
    const QString a = QString::fromLocal8Bit(argv[i]);
    if (a == QLatin1String("--dry-run")) {
      dryRun = true;
    } else if (a == QLatin1String("--migrate-from")) {
      requested = true; // value, if any, is the next argument
      if (i + 1 < argc) {
        const QString next = QString::fromLocal8Bit(argv[i + 1]);
        if (!next.startsWith(QLatin1Char('-')))
          from = next;
      }
    } else if (a.startsWith(QLatin1String("--migrate-from="))) {
      requested = true;
      from = a.section(QLatin1Char('='), 1);
    }
  }
  if (!requested)
    return -1;

  // Accept the friendly fork name ("whatsie") or a raw application name.
  const QString oldApp =
      from.compare(QStringLiteral("whatsie"), Qt::CaseInsensitive) == 0
          ? QStringLiteral("WhatSie")
          : from;

  const QStringList lines =
      migrateApp(oldApp, QApplication::applicationName(), dryRun);

  QTextStream out(stdout);
  if (lines.isEmpty()) {
    out << QObject::tr("Nothing to migrate from \"%1\" — already migrated, or "
                       "no data found there.")
               .arg(from)
        << '\n';
  } else {
    out << (dryRun ? QObject::tr("Would copy:") : QObject::tr("Copied:")) << '\n';
    for (const QString &l : lines)
      out << "  " << l << '\n';
    if (dryRun)
      out << QObject::tr("Run again without --dry-run to perform the copy.")
          << '\n';
  }
  return 0;
}

// `whatly --unread` prints the running instance's unread total (per profile) and
// exits — for panels, scripts and status bars. The running app keeps the count
// in a runtime file (see MainWindow::updateTrayUnread); this just reads it, so
// it prints 0 when nothing is running. Returns an exit code when handled, or -1.
static int runUnreadQuery(int argc, char *argv[]) {
  bool requested = false;
  for (int i = 1; i < argc; ++i) {
    const QString a = QString::fromLocal8Bit(argv[i]);
    if (a == QLatin1String("--unread") || a == QLatin1String("-u"))
      requested = true;
  }
  if (!requested)
    return -1;

  QString dir =
      Portable::location(QStandardPaths::RuntimeLocation);
  if (dir.isEmpty())
    dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
  QFile f(dir + QStringLiteral("/whatly-unread") + AppProfile::suffix());
  QString value = QStringLiteral("0");
  if (f.open(QIODevice::ReadOnly))
    value = QString::fromLatin1(f.readAll()).trimmed();
  QTextStream(stdout) << (value.isEmpty() ? QStringLiteral("0") : value) << '\n';
  return 0;
}

// Permission types we had no prompt for were denied outright and the denial was
// written to the settings, so they stayed denied forever even once we learned
// how to ask. Clipboard reads were the casualty: WhatsApp Web could not read an
// image out of the clipboard, and pasting failed with "1 image you tried adding
// has no content". Drop those stored denials once so they are asked properly.
// A user who then answers "no" keeps that answer — this only clears the ones
// nobody was ever asked about.
static void clearSilentlyDeniedPermissions() {
  QSettings &s = SettingsManager::instance().settings();
  if (s.value(QStringLiteral("permissionPromptsFixed"), false).toBool())
    return;

  const QList<QWebEnginePermission::PermissionType> previouslyUnprompted = {
      QWebEnginePermission::PermissionType::ClipboardReadWrite,
      QWebEnginePermission::PermissionType::LocalFontsAccess,
  };

  s.beginGroup(QStringLiteral("permissions"));
  for (const auto type : previouslyUnprompted) {
    const QString key = QString::number(static_cast<int>(type));
    if (s.contains(key) && !s.value(key).toBool()) {
      qInfo() << "Clearing permission denial that was never asked for:" << key;
      s.remove(key);
    }
  }
  s.endGroup();
  s.setValue(QStringLiteral("permissionPromptsFixed"), true);
}

// The theme used to be stored as whatever the combo box said, and the combo box
// is translated — so running the app in Spanish wrote windowTheme=claro, and
// every comparison against "dark" then failed for good: the app could switch to
// light and never back. The setting is keyed on the entry's position now, but a
// value written by an older build has to be repaired, and there is no way to
// know which language it was in. Anything unrecognised falls back to light,
// which is the default anyway.
static void normalizeWindowTheme() {
  QSettings &s = SettingsManager::instance().settings();
  const QString theme = s.value(QStringLiteral("windowTheme")).toString();
  if (theme.isEmpty() || theme == QLatin1String("dark") ||
      theme == QLatin1String("light"))
    return;

  qInfo() << "Repairing a theme setting written in the display language:"
          << theme << "-> light";
  s.setValue(QStringLiteral("windowTheme"), QStringLiteral("light"));
}

// The tr() strings were never actually translated: no QTranslator was ever
// installed and the .ts files were not even compiled, so the Italian
// translation in the tree had never once been used. Load one for the system
// locale, falling back to English when there is none — which is every locale
// but Italian for now.
//
// Note this only covers Whatly's own interface. The language of the chats
// themselves is WhatsApp Web's, chosen by WhatsApp from the account and the
// browser locale; the app neither sets nor can override it.
static void installTranslations() {
  // An explicit choice wins over the system locale — the whole point of the
  // request behind this: there was no way to pick a language at all. Empty
  // means "follow the system".
  const QString chosen = SettingsManager::instance()
                             .settings()
                             .value(QStringLiteral("language"))
                             .toString();
  const QLocale locale =
      chosen.isEmpty() ? QLocale::system() : QLocale(chosen);

  // Qt's own strings first (standard dialogs, shortcuts, and so on).
  auto *qtTranslator = new QTranslator(qApp);
  if (qtTranslator->load(locale, QStringLiteral("qtbase"), QStringLiteral("_"),
                         QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
    qApp->installTranslator(qtTranslator);
  }

  // Then Whatly's. qt_add_translations compiles src/i18n/<name>.ts into
  // :/i18n/<name>.qm, so try the full locale before the bare language.
  auto *appTranslator = new QTranslator(qApp);
  const QStringList candidates = {
      locale.name(),                      // it_IT
      locale.name().section('_', 0, 0),   // it
  };
  for (const QString &candidate : candidates) {
    if (appTranslator->load(QStringLiteral(":/i18n/%1.qm").arg(candidate))) {
      qApp->installTranslator(appTranslator);
      // Qt works it out from a translation of its own, which it has for some of
      // these languages, not for Urdu, and not in every package.
      qApp->setLayoutDirection(locale.textDirection());
      qInfo() << "Loaded interface translation for" << candidate;
      return;
    }
  }
}

// Must run before QApplication is created so Qt WebEngine picks these up.
static void setChromiumFlags() {
  // A user who sets the variable themselves takes full control; don't touch it.
  if (!qEnvironmentVariableIsEmpty("QTWEBENGINE_CHROMIUM_FLAGS"))
    return;

  // The always-on base: never-wanted browser cruft, plus (on Linux) no sandbox.
  // The GPU / process-model / WebRTC / JS-heap switches come from the user's
  // Performance settings (Performance::chromiumFlagFragment), which default to
  // the historical behaviour — GPU off on Linux — but can now be tuned or turned
  // back on. The sandbox stays on for Windows.
#ifdef Q_OS_WIN
  QString flags = QStringLiteral(
      "--disable-translate --disable-extensions "
      "--disable-component-update --disable-default-apps");
#else
  QString flags = QStringLiteral(
      "--disable-translate --disable-extensions --disable-component-update "
      "--disable-default-apps --no-sandbox");
#endif
  if (const QString perf = Performance::chromiumFlagFragment(); !perf.isEmpty())
    flags += QLatin1Char(' ') + perf;

  // With the custom (frameless) window frame, WhatsApp Web stops fetching older
  // messages after switching chats and back (issue #104) — the page behaves as
  // if it were in the background. A frameless window can read to the compositor
  // as occluded/backgrounded, and Chromium then throttles the renderer and its
  // timers, which is what stalls WhatsApp's multi-device message sync (a real
  // browser, never frameless this way, is unaffected). Turn that throttling off
  // for exactly this case, so the page keeps syncing whatever the frame does.
  // Only when the custom frame is on, so the default behaviour is unchanged.
  if (CustomTitleBar::isEnabled())
    flags += QStringLiteral(" --disable-backgrounding-occluded-windows "
                            "--disable-renderer-backgrounding "
                            "--disable-background-timer-throttling");
#if defined(QT_DEBUG) || defined(WHATLY_DOGFOOD)
  flags.prepend(QStringLiteral("--remote-debugging-port=9421 "));
#endif

  // A user-set interface scale (Settings) feeds the same QT_SCALE_FACTOR path,
  // but only when the environment did not already set one (an explicit env var
  // always wins). Must happen before QApplication reads QT_SCALE_FACTOR.
  if (qEnvironmentVariable("QT_SCALE_FACTOR").isEmpty()) {
    const double stored = Performance::interfaceScaleFactor();
    if (stored > 0.0)
      qputenv("QT_SCALE_FACTOR", QByteArray::number(stored));
  }

  // #203: scale the web content to match the widget scale, so a single
  // QT_SCALE_FACTOR gives a HiDPI/4K display a bigger UI *and* bigger page
  // chrome instead of leaving WhatsApp Web tiny next to a scaled-up window.
  const QString scale = qEnvironmentVariable("QT_SCALE_FACTOR");
  if (!scale.isEmpty()) {
    bool ok = false;
    scale.toDouble(&ok);
    if (ok)
      flags += QStringLiteral(" --force-device-scale-factor=") + scale;
  }
  // #221: let WhatsApp Web run at the display's full refresh rate instead of
  // Chromium's default cap, for the users who explicitly ask for it.
  if (qEnvironmentVariableIntValue("WHATLY_MAX_FPS") > 0)
    flags += QStringLiteral(" --disable-frame-rate-limit");

  qputenv("QTWEBENGINE_CHROMIUM_FLAGS", flags.toUtf8());
}

// Quiet the font-database fallback chatter. The language picker lists every
// interface language by its native name (हिन्दी, বাংলা, العربية…), so Qt renders
// scripts the default sans family does not itself carry and logs
// "qt.text.font.db: OpenType support missing for <font>, script N" for each — even
// though it then composes the text correctly from the per-script Noto families.
// That is fallback working as designed (no single sans font covers every script;
// Noto is split per script on purpose), so it is pure noise. Silence that whole
// category, appending only to whatever rules the user already set so an explicit
// override of theirs still wins. Must run before the first log line: Qt's logging
// registry reads QT_LOGGING_RULES the first time anything logs, and does not
// re-read it afterwards, so setting it after the "starting…" qWarning was too late.
static void quietFontFallbackWarnings() {
  const QByteArray existing = qgetenv("QT_LOGGING_RULES");
  const QByteArray rule = "qt.text.font.db=false";
  if (existing.isEmpty())
    qputenv("QT_LOGGING_RULES", rule);
  else if (!existing.contains("qt.text.font.db"))
    qputenv("QT_LOGGING_RULES", existing + ';' + rule);
}

// Falling back to XCB only when the Wayland backing store actually fails, rather
// than forcing it on every NVIDIA-on-Wayland session (issue #84). Forcing it up
// front was too broad: a Wayland setup that works then ran on XWayland, where the
// NVIDIA GL stack can crash the renderer in a loop. Instead a message handler
// watches Qt's own log for the one failure that means the window cannot paint,
// and relaunchInXcbIfBlank() switches platforms once if it appears.
#ifdef Q_OS_LINUX
static QtMessageHandler g_prevMsgHandler = nullptr;
static std::atomic<bool> g_rhiBackingStoreFailed{false};

static void rhiWatchMessageHandler(QtMsgType type, const QMessageLogContext &ctx,
                                   const QString &msg) {
  // The exact #84 failure: the top-level widget's backing store cannot obtain a
  // QRhi, so nothing is painted and the window is blank and unfocusable.
  if (msg.contains(QLatin1String(
          "Failed to create QRhi for QBackingStoreRhiSupport")) ||
      msg.contains(QLatin1String("Failed to get a QRhi from the top-level")))
    g_rhiBackingStoreFailed.store(true);
  if (g_prevMsgHandler)
    g_prevMsgHandler(type, ctx, msg);
}

// Arms the watch when the policy says to; returns whether it was armed so the
// caller knows to schedule the post-startup check. Must run before QApplication.
static bool armWaylandRhiFallback() {
  const bool userChosePlatform =
      !qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM");
  const bool waylandSession =
      !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") ||
      qgetenv("XDG_SESSION_TYPE") == QByteArrayLiteral("wayland");
  const bool alreadyTried =
      qgetenv("WHATLY_XCB_FALLBACK") == QByteArrayLiteral("1");
  if (!Utils::shouldArmWaylandRhiFallback(userChosePlatform, waylandSession,
                                          alreadyTried))
    return false;
  g_prevMsgHandler = qInstallMessageHandler(rhiWatchMessageHandler);
  return true;
}

// If the backing store failed, relaunch this same process once on XCB, guarded
// by WHATLY_XCB_FALLBACK so a failure there does not loop. Called shortly after
// the window is shown, by which point the failure (if any) has been logged.
static void relaunchInXcbIfBlank(int argc, char *argv[]) {
  if (!g_rhiBackingStoreFailed.load())
    return;
  qInfo().noquote()
      << "whatly: the Wayland backing store could not initialise a renderer "
         "(issue #84); relaunching on the XCB platform. Set "
         "QT_QPA_PLATFORM=wayland to force Wayland.";
  QStringList args;
  for (int i = 1; i < argc; ++i) {
    const QString a = QString::fromLocal8Bit(argv[i]);
    if (a.startsWith(QLatin1String("--restart-wait=")))
      continue; // stale from a previous restart; not ours to carry
    args << a;
  }
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("xcb"));
  env.insert(QStringLiteral("WHATLY_XCB_FALLBACK"), QStringLiteral("1"));
  QProcess proc;
  proc.setProgram(QCoreApplication::applicationFilePath());
  proc.setArguments(args);
  proc.setProcessEnvironment(env);
  if (proc.startDetached())
    qApp->quit();
}
#endif

// "Restart now" starts this process while the old one is still shutting down.
// SingleApplication would see that one and hand these arguments over instead of
// starting up, leaving nothing running at all, so wait for it to go first. It
// is a wait, not a kill: the old instance is quitting through its own quit
// path, which is what writes the window layout and the settings out.
static void waitForPreviousInstance(int argc, char *argv[]) {
  qint64 pid = 0;
  const QLatin1String flag("--restart-wait=");
  for (int i = 1; i < argc; ++i) {
    const QString arg = QString::fromLocal8Bit(argv[i]);
    if (arg.startsWith(flag)) {
      pid = arg.mid(flag.size()).toLongLong();
      break;
    }
  }
  if (pid <= 0)
    return;
#ifdef Q_OS_WIN
  if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid))) {
    WaitForSingleObject(h, 20000); // never hang for ever on a wedged instance
    CloseHandle(h);
  }
#else
  for (int i = 0; i < 400 && ::kill(static_cast<pid_t>(pid), 0) == 0; ++i)
    QThread::msleep(50);
#endif
  // The lock file/socket can outlive the process by a moment.
  QThread::msleep(300);
}

// `--self-test`, for checking a package on a clean system: exit code 0 once
// WhatsApp Web has loaded, 1 if it fails or takes too long. Give it a throwaway
// home or --profile; it is a normal start in every other way.
static void startSelfTest(MainWindow *window) {
  const auto finish = [](bool ok, const QString &detail) {
    QTextStream(stdout) << "self-test: " << (ok ? "ok" : "FAILED") << ", "
                        << detail << "\n";
    QCoreApplication::exit(ok ? 0 : 1);
  };
  auto *view = window->findChild<QWebEngineView *>();
  if (!view) {
    QTimer::singleShot(0, window, [finish] {
      finish(false, QStringLiteral("there is no web view"));
    });
    return;
  }
  QTimer::singleShot(90000, window, [finish] {
    finish(false, QStringLiteral("the page did not load in 90 seconds"));
  });
  QObject::connect(view, &QWebEngineView::loadFinished, window, [=](bool ok) {
    const QString host = view->url().host();
    if (!ok || host != QLatin1String("web.whatsapp.com"))
      return finish(false, QStringLiteral("could not load the page (%1)").arg(host));
    view->page()->runJavaScript(
        QStringLiteral("!!(window.MediaSource&&MediaSource.isTypeSupported("
                       "'video/mp4; codecs=\"avc1.42E01E, mp4a.40.2\"'))"),
        [finish](const QVariant &mp4) {
          finish(true, QStringLiteral("Qt %1, Chromium %2, MP4 video %3")
                           .arg(QLatin1String(qVersion()),
                                QLatin1String(qWebEngineChromiumVersion()),
                                mp4.toBool() ? QStringLiteral("supported")
                                             : QStringLiteral("not supported")));
        });
  });
}

int main(int argc, char *argv[]) {
  Portable::init(); // before anything that has a place on disk
  quietFontFallbackWarnings(); // before the first log; the rules are read once
  DebugLog::install();   // before anything can log

  // Which build this is, as the first thing logged. A bug report, or a tester
  // saying a fix did not work, is only worth as much as the certainty about what
  // was actually running: an install that did not replace the previous one, or a
  // build from the wrong branch, otherwise looks exactly like a fix that failed.
  // The branch is included for that second case. qWarning, not qInfo, so a
  // release build prints it too, and it lands in the log the bug reporter sends.
  // WHATLY_BUILD_LABEL is empty unless a build sets it, to mark a test build.
  qWarning().noquote()
      << QStringLiteral("whatly: starting %1 (%2 on %3, built %4)%5")
             .arg(QLatin1String(VERSIONSTR), QLatin1String(GIT_HASH),
                  QLatin1String(GIT_BRANCH), QLatin1String(BUILD_TIMESTAMP),
                  QLatin1String(WHATLY_BUILD_LABEL));

  waitForPreviousInstance(argc, argv);

  // Which account this is has to be settled before anything else: it feeds the
  // single-instance key below, the settings file, and the WebEngine storage,
  // all of which are fixed the moment they are first touched. Parsed straight
  // from argv because QCommandLineParser needs a QApplication that does not
  // exist yet.
  AppProfile::initFromArgs(argc, argv);
  SafeMode::initFromArgs(argc, argv); // the Chromium flags below depend on it

  // Qt6 on Linux routes qDebug/qWarning to journald when the process is not
  // attached to a TTY (e.g. when launched from an IDE).  Force stderr output
  // so the IDE Run console always captures debug logs.
#ifdef QT_DEBUG
  qputenv("QT_FORCE_STDERR_LOGGING", "1");
#endif

  // The machine name is lowercase — it is the leaf of every QStandardPaths
  // location (~/.local/share/shakaran/whatly, ~/.config/shakaran/whatly.conf)
  // and of the settings file. The human-facing name, shown in window titles and
  // the About box, is set separately so those read "Whatly", not "whatly".
  //
  // These must come before the FIRST read of any setting. SettingsManager is a
  // function-local static that takes the application and organization names once,
  // when it is constructed, and setChromiumFlags() below reads a setting (the
  // custom-frame flag). Named after that first read, the singleton spends the
  // whole run pointing at an unnamed store: every read returns its default —
  // light theme, no accounts, follow-system-theme off — and every write is
  // discarded, so the app looks like a first run on every launch.
  QApplication::setApplicationName(kAppName);
  QApplication::setApplicationDisplayName(kAppDisplayName);
  QApplication::setDesktopFileName(kAppId);
  QApplication::setOrganizationDomain(kOrgDomain);
  QApplication::setOrganizationName(kOrgName);
  QApplication::setApplicationVersion(VERSIONSTR);

  // `--mcp` is a pipe between an AI client and the running instance. Handled
  // before anything graphical: it needs no display, must not count as a launch,
  // and must keep stdout for the protocol alone.
  for (int i = 1; i < argc; ++i) {
    if (qstrcmp(argv[i], "--mcp") == 0) {
      QCoreApplication pipe(argc, argv);
      return Mcp::runStdio();
    }
  }

  // Detect a previous launch that crashed before WhatsApp Web loaded, so the
  // Chromium flags built next can escalate to safer rendering (issue #3).
  Performance::evaluateStartup();

  setChromiumFlags();
#ifdef Q_OS_LINUX
  // Watch for the Wayland backing-store RHI failure (issue #84); if it happens,
  // relaunchInXcbIfBlank() below switches to XCB once. Must be armed before
  // QApplication so the handler sees the failure as the window is created.
  const bool rhiWatchArmed = armWaylandRhiFallback();
#endif

  // The account id is folded into SingleApplication's instance key (it hashes
  // userData into the key), so two accounts are two primary instances that do
  // not see each other, while a second launch of the *same* account still
  // collapses into the running one. The default account passes nothing, keeping
  // its key byte-for-byte what it was.
  SingleApplication instance(argc, argv, true, SingleApplication::Mode::User,
                             1000,
                             // Not the same program as an installed one.
                             AppProfile::id() + Portable::root());
  instance.setQuitOnLastWindowClosed(false);

#ifdef Q_OS_WIN
  // Started from the Windows system directory — what a bare shell prompt hands
  // you — Qt WebEngine resolves Chromium's DLLs against the wrong copies and
  // aborts before the first page loads (EXCEPTION_BREAKPOINT, 0x80000003).
  // Launching from the executable's own directory is reliable, so correct only
  // that one case. Any other working directory is left exactly as it was, so
  // relative paths given on the command line (`--send --attach ./photo.jpg`)
  // still resolve against the directory the user ran the command from.
  {
    const QString systemRoot = qEnvironmentVariable("SystemRoot");
    if (!systemRoot.isEmpty() &&
        QDir(QDir::currentPath()) ==
            QDir(systemRoot + QStringLiteral("/System32")))
      QDir::setCurrent(QCoreApplication::applicationDirPath());
  }
#endif
  instance.setWindowIcon(appWindowIcon());
  Accessibility::install(&instance);

  // Now that the app/org names (and thus the data path) are set, persist
  // Chromium's own fd-2 output to a file for bug reports. Must be before Qt
  // WebEngine starts, which the profile creation below is the first to do.
  // Only the primary instance does it: capturing rotates the file, and a second
  // launch that is about to hand over and exit would otherwise move the running
  // instance's log aside and, on the launch after that, delete it.
  if (!instance.isSecondary())
    DebugLog::captureNativeStderr();

  // Install the configured network proxy before any account profile opens a
  // connection (Qt WebEngine honours the application-wide proxy).
  NetworkProxy::applyToApplication();

  // The manual migration flag is handled before any settings are read or
  // written, so --dry-run stays side-effect free and a real copy is not
  // pre-empted by the automatic first-run migration below. Registered in the
  // parser further down only so it appears in --help.
  if (const int rc = runCliMigration(argc, argv); rc >= 0)
    return rc;

  // `--unread` just reads a runtime file, so answer it here and exit without
  // spinning up the GUI or connecting to a running instance.
  if (const int rc = runUnreadQuery(argc, argv); rc >= 0)
    return rc;

  // Carry user data forward BEFORE anything reads settings. Two layout changes
  // have to be bridged: the organisation rename (keshavnrj → shakaran) and the
  // application rename (WhatSie → whatly), each of which moves every
  // QStandardPaths location — settings and the WebEngine profile that holds the
  // WhatsApp session alike. QSettings caches whatever it reads the first time it
  // is opened, so the copy must be in place before that first read, which
  // installTranslations() below triggers.
  if (!Portable::isActive()) {
    migrateLegacyUserData();
    migrateAppRename();
  }

  installTranslations();
  clearSilentlyDeniedPermissions();
  normalizeWindowTheme();

  // #76: apply the user's chosen interface font size (menus, dialogs, settings).
  // 0/unset leaves Qt's default alone. WhatsApp Web's own text is unaffected;
  // that is the page zoom's job.
  if (const int ptSize = SettingsManager::instance()
                             .settings()
                             .value("interfaceFontSize", 0)
                             .toInt();
      ptSize > 0) {
    QFont f = qApp->font();
    f.setPointSize(ptSize);
    qApp->setFont(f);
  }

  // Mirror the bundled dictionaries into the writable user directory (and keep
  // any the user dropped there), so spell-check languages can be added without
  // touching a read-only bundle. Must run before dictionaryPath() reads it.
  Dictionaries::syncUserDictionaries();

  // Qt reads QTWEBENGINE_DICTIONARIES_PATH once, when the profile is
  // constructed, so this has to happen before anything touches the profile.
  // Without it Chromium looks beside the executable, finds nothing, and the
  // spell checker silently does nothing at all — which is how it shipped.
  const QString dictionaries = Dictionaries::dictionaryPath();
  if (dictionaries.isEmpty())
    qWarning() << "No spell-check dictionaries found; spell checking is off";
  else
    qputenv("QTWEBENGINE_DICTIONARIES_PATH", dictionaries.toLocal8Bit());


  QCommandLineParser parser;
  parser.setApplicationDescription(
      QObject::tr("Feature rich WhatsApp web client based on Qt WebEngine"));

  QList<QCommandLineOption> secondaryInstanceCLIOptions;

  QCommandLineOption showCLIHelpOption(
      QStringList() << "h"
                    << "help",
      QObject::tr("Displays help on commandline options"));

  QCommandLineOption openSettingsOption(
      QStringList() << "s"
                    << "open-settings",
      QObject::tr("Opens Settings dialog in a running instance of ") +
          QApplication::applicationDisplayName());

  QCommandLineOption lockAppOption(QStringList() << "l"
                                                 << "lock-app",
                                   QObject::tr("Locks a running instance of ") +
                                       QApplication::applicationDisplayName());

  QCommandLineOption openAboutOption(
      QStringList() << "i"
                    << "open-about",
      QObject::tr("Opens About dialog in a running instance of ") +
          QApplication::applicationDisplayName());

  QCommandLineOption openScheduledOption(
      QStringList() << "open-scheduled",
      QObject::tr("Opens the scheduled messages dialog in a running instance "
                  "of ") +
          QApplication::applicationDisplayName());

  QCommandLineOption toggleThemeOption(
      QStringList() << "t"
                    << "toggle-theme",
      QObject::tr(
          "Toggle between dark & light theme in a running instance of ") +
          QApplication::applicationDisplayName());

  QCommandLineOption reloadAppOption(
      QStringList() << "r"
                    << "reload-app",
      QObject::tr("Reload the app in a running instance of ") +
          QApplication::applicationDisplayName());

  QCommandLineOption newChatOption(
      QStringList() << "n"
                    << "new-chat",
      QObject::tr("Open new chat prompt in a running instance of ") +
          QApplication::applicationDisplayName());

  QCommandLineOption buildInfoOption(QStringList() << "b"
                                                   << "build-info",
                                     "Shows detailed current build infomation");

  // Already consumed by AppProfile::initFromArgs() before QApplication existed;
  // registered here only so it shows up in --help and does not trip the parser
  // as an unknown option.
  QCommandLineOption profileOption(
      QStringList() << "p"
                    << "profile",
      QObject::tr("Run as a separate account with its own session and settings, "
                  "in its own window"),
      QStringLiteral("name"));

  // Likewise consumed by waitForPreviousInstance() before QApplication existed.
  // It MUST be registered even though nothing reads it here: the parser rejects
  // an unknown option outright, so a restart would spawn a process that put up
  // "Unknown option 'restart-wait'" and died, leaving nothing running at all.
  QCommandLineOption restartWaitOption(
      QStringList() << "restart-wait",
      QObject::tr("Internal: wait for the process with this id to exit before "
                  "starting, used by \"Restart now\""),
      QStringLiteral("pid"));

  QCommandLineOption showAppWindowOption(
      QStringList() << "w"
                    << "show-window",
      QObject::tr("Show main window of running instance of ") +
          QApplication::applicationDisplayName());

  // Handled early by runCliMigration() before settings are touched; registered
  // here only so they are documented in --help and not rejected as unknown.
  QCommandLineOption migrateFromOption(
      QStringList() << "migrate-from",
      QObject::tr("Copy settings and the logged-in session from a previous "
                  "install (e.g. the older \"whatsie\" build) into this one, "
                  "then exit"),
      QStringLiteral("name"));

  QCommandLineOption dryRunOption(
      QStringList() << "dry-run",
      QObject::tr("With --migrate-from, only report what would be copied"));

  parser.addOption(showCLIHelpOption);
  parser.addVersionOption();
  parser.addOption(buildInfoOption);
  parser.addOption(showAppWindowOption);
  parser.addOption(openSettingsOption);
  parser.addOption(lockAppOption);
  parser.addOption(openAboutOption);
  parser.addOption(openScheduledOption);
  parser.addOption(toggleThemeOption);
  parser.addOption(reloadAppOption);
  parser.addOption(newChatOption);
  parser.addOption(profileOption);
  parser.addOption(restartWaitOption);
  QCommandLineOption unreadOption(
      QStringList() << "u"
                    << "unread",
      QObject::tr("Print the current unread message count and exit"));

  // Send a message from the command line to the already-running instance of
  // this profile (issue: send by command / API).
  QCommandLineOption sendOption(
      QStringList() << "send",
      QObject::tr("Send a message via the running instance, then exit (needs "
                  "--to and --message)"));
  QCommandLineOption toOption(
      QStringList() << "to",
      QObject::tr("Recipient for --send: a phone number (international), a "
                  "group id, or a contact name"),
      QStringLiteral("recipient"));
  QCommandLineOption messageOption(
      QStringList() << "message",
      QObject::tr("Message text for --send"), QStringLiteral("text"));
  QCommandLineOption fileOption(
      QStringList() << "file",
      QObject::tr("Attach a file for --send (its --message, if any, becomes the "
                  "caption)"),
      QStringLiteral("path"));
  QCommandLineOption captionOption(
      QStringList() << "caption",
      QObject::tr("Caption for the --file attachment (alias of --message)"),
      QStringLiteral("text"));
  QCommandLineOption backendOption(
      QStringList() << "backend",
      QObject::tr("How --send delivers: 'web' (the running WhatsApp Web "
                  "session) or 'cloud' (Meta WhatsApp Business Cloud API)"),
      QStringLiteral("web|cloud"), QStringLiteral("web"));
  // Reusable message templates (per account).
  QCommandLineOption templateOption(
      QStringList() << "template",
      QObject::tr("Use the saved template of this name as the --send message "
                  "(fill its {{fields}} with --var)"),
      QStringLiteral("name"));
  QCommandLineOption varOption(
      QStringList() << "var",
      QObject::tr("Fill a template field: key=value (repeatable)"),
      QStringLiteral("key=value"));
  QCommandLineOption templateListOption(
      QStringList() << "template-list",
      QObject::tr("List the saved message templates and exit"));
  QCommandLineOption templateSetOption(
      QStringList() << "template-set",
      QObject::tr("Save (or replace) a message template, then exit: name=body"),
      QStringLiteral("name=body"));
  QCommandLineOption templateRemoveOption(
      QStringList() << "template-remove",
      QObject::tr("Delete the saved message template of this name, then exit"),
      QStringLiteral("name"));
  // Auto-reply ("listener") management.
  QCommandLineOption autoReplyOnOption(
      QStringList() << "autoreply-on",
      QObject::tr("Turn auto-reply to incoming messages on, then exit"));
  QCommandLineOption autoReplyOffOption(
      QStringList() << "autoreply-off",
      QObject::tr("Turn auto-reply off, then exit"));
  QCommandLineOption autoReplyListOption(
      QStringList() << "autoreply-list",
      QObject::tr("List the active auto-reply rules (status included) and exit"));
  QCommandLineOption autoReplyFileOption(
      QStringList() << "autoreply-file",
      QObject::tr("Use this JSON file as a source of auto-reply rules, then "
                  "exit (empty to clear)"),
      QStringLiteral("path"));
  // Meta WhatsApp Business Cloud API configuration + template send.
  QCommandLineOption cloudPhoneIdOption(
      QStringList() << "cloud-phone-id",
      QObject::tr("Set the Cloud API phone-number id, then exit"),
      QStringLiteral("id"));
  QCommandLineOption cloudTokenOption(
      QStringList() << "cloud-token",
      QObject::tr("Set the Cloud API access token, then exit (stored in the "
                  "account config)"),
      QStringLiteral("token"));
  QCommandLineOption cloudApiVersionOption(
      QStringList() << "cloud-api-version",
      QObject::tr("Set the Cloud API graph version (e.g. v21.0), then exit"),
      QStringLiteral("version"));
  QCommandLineOption cloudStatusOption(
      QStringList() << "cloud-status",
      QObject::tr("Show whether the Cloud API is configured, then exit"));
  QCommandLineOption cloudTemplateOption(
      QStringList() << "cloud-template",
      QObject::tr("For --send --backend cloud: send this Meta-approved template"),
      QStringLiteral("name"));
  QCommandLineOption cloudLangOption(
      QStringList() << "cloud-lang",
      QObject::tr("Language code for --cloud-template (e.g. es, en_US)"),
      QStringLiteral("code"), QStringLiteral("en_US"));
  QCommandLineOption cloudParamOption(
      QStringList() << "cloud-param",
      QObject::tr("A positional body parameter for --cloud-template (repeatable)"),
      QStringLiteral("value"));
  // Local HTTP API (loopback only) configuration.
  QCommandLineOption localApiOnOption(
      QStringList() << "localapi-on",
      QObject::tr("Enable the local HTTP API, then exit"));
  QCommandLineOption localApiOffOption(
      QStringList() << "localapi-off",
      QObject::tr("Disable the local HTTP API, then exit"));
  QCommandLineOption localApiPortOption(
      QStringList() << "localapi-port",
      QObject::tr("Set the local HTTP API port (default 8590), then exit"),
      QStringLiteral("port"));
  QCommandLineOption localApiTokenOption(
      QStringList() << "localapi-token",
      QObject::tr("Set the local HTTP API bearer token, then exit"),
      QStringLiteral("token"));
  QCommandLineOption localApiStatusOption(
      QStringList() << "localapi-status",
      QObject::tr("Show the local HTTP API configuration, then exit"));
  // MCP server: lets an AI client read chats through the local API.
  QCommandLineOption mcpOption(
      QStringList() << "mcp",
      QObject::tr("Run as an MCP server on stdin/stdout, for AI clients"));
  QCommandLineOption mcpEnableOption(
      QStringList() << "mcp-enable",
      QObject::tr("Allow AI clients to read chats, then exit"));
  QCommandLineOption mcpDisableOption(
      QStringList() << "mcp-disable",
      QObject::tr("Stop AI clients from reading chats, then exit"));
  // Cloud API webhook (incoming messages) configuration.
  QCommandLineOption mcpProposeOption(
      QStringList() << QStringLiteral("mcp-allow-proposing"),
      QObject::tr("Allow AI clients to propose messages, each one shown to you "
                  "before it is sent, then exit"));
  QCommandLineOption safeModeOption(
      QStringList() << QStringLiteral("safe-mode"),
      QObject::tr("Start without GPU, custom CSS, addons, themes or spell "
                  "checking, to find the cause of a problem"));
  // For packaging: does this build start and load the page here?
  QCommandLineOption selfTestOption(
      QStringList() << QStringLiteral("self-test"),
      QObject::tr("Load WhatsApp Web, report whether it worked, and exit"));
  QCommandLineOption webhookOnOption(
      QStringList() << "webhook-on",
      QObject::tr("Enable receiving Cloud API webhooks, then exit"));
  QCommandLineOption webhookOffOption(
      QStringList() << "webhook-off",
      QObject::tr("Disable receiving Cloud API webhooks, then exit"));
  QCommandLineOption webhookVerifyTokenOption(
      QStringList() << "webhook-verify-token",
      QObject::tr("Set the Cloud API webhook verify token, then exit"),
      QStringLiteral("token"));
  QCommandLineOption webhookAppSecretOption(
      QStringList() << "webhook-app-secret",
      QObject::tr("Set the Meta app secret for webhook signature checks, then exit"),
      QStringLiteral("secret"));
  QCommandLineOption webhookStatusOption(
      QStringList() << "webhook-status",
      QObject::tr("Show the Cloud API webhook configuration, then exit"));

  parser.addOption(migrateFromOption);
  parser.addOption(dryRunOption);
  parser.addOption(unreadOption);
  parser.addOption(sendOption);
  parser.addOption(toOption);
  parser.addOption(messageOption);
  parser.addOption(fileOption);
  parser.addOption(captionOption);
  parser.addOption(backendOption);
  parser.addOption(templateOption);
  parser.addOption(varOption);
  parser.addOption(templateListOption);
  parser.addOption(templateSetOption);
  parser.addOption(templateRemoveOption);
  parser.addOption(autoReplyOnOption);
  parser.addOption(autoReplyOffOption);
  parser.addOption(autoReplyListOption);
  parser.addOption(autoReplyFileOption);
  parser.addOption(cloudPhoneIdOption);
  parser.addOption(cloudTokenOption);
  parser.addOption(cloudApiVersionOption);
  parser.addOption(cloudStatusOption);
  parser.addOption(cloudTemplateOption);
  parser.addOption(cloudLangOption);
  parser.addOption(cloudParamOption);
  parser.addOption(localApiOnOption);
  parser.addOption(localApiOffOption);
  parser.addOption(localApiPortOption);
  parser.addOption(localApiTokenOption);
  parser.addOption(localApiStatusOption);
  parser.addOption(mcpOption); // handled above; here for --help
  parser.addOption(mcpEnableOption);
  parser.addOption(mcpDisableOption);
  parser.addOption(mcpProposeOption);
  parser.addOption(safeModeOption);
  parser.addOption(selfTestOption);
  parser.addOption(webhookOnOption);
  parser.addOption(webhookOffOption);
  parser.addOption(webhookVerifyTokenOption);
  parser.addOption(webhookAppSecretOption);
  parser.addOption(webhookStatusOption);

  secondaryInstanceCLIOptions << showAppWindowOption << openSettingsOption
                              << lockAppOption << openAboutOption
                              << openScheduledOption << toggleThemeOption
                              << reloadAppOption << newChatOption;

  parser.process(instance);

  if (parser.isSet(showCLIHelpOption)) {
    parser.showHelp();
  }

  if (parser.isSet(buildInfoOption)) {

    qInfo().noquote()
        << parser.applicationDescription() << "\n"
        << QStringLiteral("version: %1, branch: %2, commit: %3, built_at: %4")
               .arg(VERSIONSTR, GIT_BRANCH, GIT_HASH, BUILD_TIMESTAMP);
    return 0;
  }

  // Template management operates directly on this profile's settings and exits;
  // it needs neither a running instance nor the GUI.
  if (parser.isSet(templateListOption)) {
    QTextStream out(stdout);
    const auto list = MessageTemplates::all();
    for (const auto &t : list)
      out << t.name << '\n';
    return 0;
  }
  if (parser.isSet(templateSetOption)) {
    const QString spec = parser.value(templateSetOption);
    const qsizetype eq = spec.indexOf(QLatin1Char('='));
    if (eq <= 0) {
      QTextStream(stderr)
          << "whatly --template-set: expected name=body\n";
      return 2;
    }
    MessageTemplates::set(spec.left(eq), spec.mid(eq + 1));
    SettingsManager::instance().settings().sync();
    QTextStream(stdout) << "Saved template " << spec.left(eq) << '\n';
    return 0;
  }
  if (parser.isSet(templateRemoveOption)) {
    const QString name = parser.value(templateRemoveOption);
    const bool removed = MessageTemplates::remove(name);
    SettingsManager::instance().settings().sync();
    QTextStream(removed ? stdout : stderr)
        << (removed ? "Removed template " : "No such template: ") << name
        << '\n';
    return removed ? 0 : 1;
  }

  // Auto-reply management operates on this profile's settings and exits.
  if (parser.isSet(autoReplyOnOption) || parser.isSet(autoReplyOffOption)) {
    AutoReply::setEnabled(parser.isSet(autoReplyOnOption));
    SettingsManager::instance().settings().sync();
    QTextStream(stdout) << "Auto-reply is now "
                        << (AutoReply::isEnabled() ? "on" : "off") << '\n';
    return 0;
  }
  if (parser.isSet(autoReplyFileOption)) {
    AutoReply::setRulesFilePath(parser.value(autoReplyFileOption).trimmed());
    SettingsManager::instance().settings().sync();
    QTextStream(stdout) << "Auto-reply rules file set to: "
                        << (AutoReply::rulesFilePath().isEmpty()
                                ? QStringLiteral("(none)")
                                : AutoReply::rulesFilePath())
                        << '\n';
    return 0;
  }
  if (parser.isSet(autoReplyListOption)) {
    QTextStream out(stdout);
    out << "Auto-reply: " << (AutoReply::isEnabled() ? "ON" : "OFF") << '\n';
    const auto rules = AutoReply::activeRules();
    for (const auto &r : rules)
      out << "  [" << AutoReply::matchTypeName(r.type) << (r.enabled ? "" : ", disabled")
          << "] " << r.pattern << " -> " << r.reply << '\n';
    if (rules.isEmpty())
      out << "  (no rules)\n";
    return 0;
  }

  // Cloud API configuration operates on this profile's settings and exits.
  if (parser.isSet(cloudPhoneIdOption) || parser.isSet(cloudTokenOption) ||
      parser.isSet(cloudApiVersionOption)) {
    if (parser.isSet(cloudPhoneIdOption))
      CloudApi::setPhoneNumberId(parser.value(cloudPhoneIdOption));
    if (parser.isSet(cloudTokenOption))
      CloudApi::setAccessToken(parser.value(cloudTokenOption));
    if (parser.isSet(cloudApiVersionOption))
      CloudApi::setApiVersion(parser.value(cloudApiVersionOption));
    SettingsManager::instance().settings().sync();
    QTextStream(stdout) << "Cloud API config updated.\n";
    return 0;
  }
  if (parser.isSet(cloudStatusOption)) {
    QTextStream(stdout)
        << "Cloud API: " << (CloudApi::isConfigured() ? "configured" : "not configured")
        << " (phone-number id " << (CloudApi::phoneNumberId().isEmpty() ? "unset" : "set")
        << ", token " << (CloudApi::accessToken().isEmpty() ? "unset" : "set")
        << ", api " << CloudApi::apiVersion() << ")\n";
    return 0;
  }

  // Local HTTP API configuration operates on this profile's settings and exits.
  // A running instance picks up the change on its next launch (or via Settings).
  if (parser.isSet(localApiOnOption) || parser.isSet(localApiOffOption) ||
      parser.isSet(localApiPortOption) || parser.isSet(localApiTokenOption)) {
    if (parser.isSet(localApiOffOption))
      LocalApi::setEnabled(false);
    if (parser.isSet(localApiOnOption))
      LocalApi::setEnabled(true);
    if (parser.isSet(localApiPortOption)) {
      bool ok = false;
      const int p = parser.value(localApiPortOption).toInt(&ok);
      if (!ok || p <= 0 || p > 65535) {
        QTextStream(stderr) << "whatly --localapi-port: a port in 1..65535 is "
                               "required\n";
        return 2;
      }
      LocalApi::setPort(p);
    }
    if (parser.isSet(localApiTokenOption))
      LocalApi::setToken(parser.value(localApiTokenOption));
    SettingsManager::instance().settings().sync();
    QTextStream(stdout) << "Local API config updated.\n";
    return 0;
  }
  if (parser.isSet(mcpProposeOption) && !parser.isSet(mcpDisableOption)) {
    LocalApi::enableProposing();
    SettingsManager::instance().settings().sync();
    QTextStream(stdout)
        << "AI clients can now propose messages from this profile. Whatly shows "
           "you each one\nand sends it only if you accept.\nUse it at your own "
           "risk. Limits, risks and disclaimer:\n"
           "https://github.com/shakaran/whatly/blob/main/docs/MCP.md\n"
        << "Restart Whatly if it is running.\n";
    if (!parser.isSet(mcpEnableOption))
      return 0;
  }
  if (parser.isSet(mcpEnableOption) || parser.isSet(mcpDisableOption)) {
    const bool on = !parser.isSet(mcpDisableOption); // off wins if both are given
    if (on)
      LocalApi::enableReading();
    else {
      LocalApi::setReadEnabled(false);
      LocalApi::setProposeEnabled(false);
    }
    SettingsManager::instance().settings().sync();
    QTextStream(stdout)
        << (on ? "AI clients can now read this profile's chats.\n"
                 "What they read is sent to the AI service they use. Messages "
                 "can contain text\nwritten to manipulate the AI. Opening a chat "
                 "can send read receipts.\nUse it at your own risk. Limits, "
                 "risks and disclaimer:\n"
                 "https://github.com/shakaran/whatly/blob/main/docs/MCP.md\n"
               : "AI clients can no longer read this profile's chats or "
                 "propose messages.\n")
        << "Restart Whatly if it is running.\n";
    return 0;
  }
  if (parser.isSet(localApiStatusOption)) {
    QTextStream(stdout)
        << "Local API: "
        << (LocalApi::isConfigured() ? "configured" : "not configured") << " ("
        << (LocalApi::isEnabled() ? "enabled" : "disabled") << ", token "
        << (LocalApi::token().isEmpty() ? "unset" : "set") << ", reading chats "
        << (LocalApi::isReadEnabled() ? "allowed" : "not allowed")
        << ", proposing messages "
        << (LocalApi::isProposeEnabled() ? "allowed" : "not allowed") << ", "
        << LocalApi::bindAddress() << ":" << LocalApi::port() << ")\n";
    return 0;
  }

  // Cloud API webhook configuration operates on this profile's settings and
  // exits. A running instance picks it up on its next launch.
  if (parser.isSet(webhookOnOption) || parser.isSet(webhookOffOption) ||
      parser.isSet(webhookVerifyTokenOption) ||
      parser.isSet(webhookAppSecretOption)) {
    if (parser.isSet(webhookOffOption))
      CloudWebhook::setEnabled(false);
    if (parser.isSet(webhookOnOption))
      CloudWebhook::setEnabled(true);
    if (parser.isSet(webhookVerifyTokenOption))
      CloudWebhook::setVerifyToken(parser.value(webhookVerifyTokenOption));
    if (parser.isSet(webhookAppSecretOption))
      CloudWebhook::setAppSecret(parser.value(webhookAppSecretOption));
    SettingsManager::instance().settings().sync();
    QTextStream(stdout) << "Cloud API webhook config updated.\n";
    return 0;
  }
  if (parser.isSet(webhookStatusOption)) {
    QTextStream(stdout)
        << "Cloud API webhook: "
        << (CloudWebhook::isEnabled() ? "enabled" : "disabled")
        << " (verify token "
        << (CloudWebhook::verifyToken().isEmpty() ? "unset" : "set")
        << ", app secret "
        << (CloudWebhook::appSecret().isEmpty() ? "unset" : "set")
        << ", served at " << LocalApi::bindAddress() << ":" << LocalApi::port()
        << "/webhook)\n";
    return 0;
  }

  // `--send` hands a message to the already-running instance of this profile
  // and exits. The web backend needs that instance's logged-in WhatsApp Web
  // session, so there must be one running; the cloud backend will not (Phase 4).
  if (parser.isSet(sendOption)) {
    bool backendOk = false;
    const Messaging::Backend backend =
        Messaging::parseBackend(parser.value(backendOption), &backendOk);
    QTextStream err(stderr);
    if (!backendOk) {
      err << "whatly --send: unknown --backend '" << parser.value(backendOption)
          << "' (use 'web' or 'cloud')\n";
      return 2;
    }
    if (!parser.isSet(toOption) || parser.value(toOption).trimmed().isEmpty()) {
      err << "whatly --send: --to <recipient> is required\n";
      return 2;
    }
    const bool cloudTemplate =
        backend == Messaging::Backend::Cloud && parser.isSet(cloudTemplateOption);
    if (!parser.isSet(messageOption) && !parser.isSet(fileOption) &&
        !parser.isSet(templateOption) && !cloudTemplate) {
      err << "whatly --send: --message, --file or --template is required\n";
      return 2;
    }
    // Resolve a template (per-account) into the message text here in the caller,
    // filling its {{fields}} from --var; any left unfilled is an error.
    QString bodyText;
    if (parser.isSet(templateOption)) {
      const QString tname = parser.value(templateOption);
      if (!MessageTemplates::exists(tname)) {
        err << "whatly --send: no such template: " << tname << '\n';
        return 2;
      }
      bodyText = Messaging::fillTemplate(
          MessageTemplates::body(tname),
          Messaging::parseVars(parser.values(varOption)));
      const QStringList missing = Messaging::templatePlaceholders(bodyText);
      if (!missing.isEmpty()) {
        err << "whatly --send: template '" << tname << "' still needs: "
            << missing.join(QStringLiteral(", "))
            << " (pass them with --var key=value)\n";
        return 2;
      }
    } else {
      bodyText = parser.isSet(captionOption) ? parser.value(captionOption)
                                             : parser.value(messageOption);
    }
    // Resolve and validate the attachment here (in the caller's working
    // directory), so the running instance receives an absolute, checked path.
    QString absFile;
    if (parser.isSet(fileOption)) {
      const QFileInfo fi(parser.value(fileOption));
      if (!fi.exists() || !fi.isFile()) {
        err << "whatly --send: file not found: " << parser.value(fileOption)
            << '\n';
        return 2;
      }
      if (!fi.isReadable()) {
        err << "whatly --send: file is not readable: " << fi.absoluteFilePath()
            << '\n';
        return 2;
      }
      // The web backend carries the bytes into the page, so cap the size; the
      // Cloud API (Phase 4) will lift this.
      constexpr qint64 kMaxWebAttachmentBytes = 3 * 1024 * 1024;
      if (backend == Messaging::Backend::Web &&
          fi.size() > kMaxWebAttachmentBytes) {
        err << "whatly --send: file is too large for the web backend ("
            << (fi.size() / 1024) << " KiB; max 3072 KiB)\n";
        return 2;
      }
      absFile = fi.absoluteFilePath();
    }

    // The cloud backend sends directly over HTTP — no running instance needed.
    if (backend == Messaging::Backend::Cloud) {
      const Messaging::Recipient rc =
          Messaging::parseRecipient(parser.value(toOption));
      if (rc.kind != Messaging::RecipientKind::PhoneNumber) {
        err << "whatly --send: the cloud backend needs a phone number in --to\n";
        return 2;
      }
      if (!CloudApi::isConfigured()) {
        err << "whatly --send: Cloud API is not configured — set "
               "--cloud-phone-id and --cloud-token first\n";
        return 1;
      }
      CloudApi::Result res;
      if (parser.isSet(cloudTemplateOption))
        res = CloudApi::sendTemplate(rc.value, parser.value(cloudTemplateOption),
                                     parser.value(cloudLangOption),
                                     parser.values(cloudParamOption));
      else if (!absFile.isEmpty())
        res = CloudApi::sendMediaFile(rc.value, absFile, bodyText);
      else
        res = CloudApi::sendText(rc.value, bodyText);
      if (res.ok) {
        QTextStream(stdout)
            << "Sent via Cloud API (message id " << res.messageId << ")\n";
        return 0;
      }
      err << "whatly --send: Cloud API send failed: " << res.error << '\n';
      return 1;
    }

    if (!instance.isSecondary()) {
      err << "whatly --send: no running Whatly for this profile"
          << AppProfile::suffix()
          << " — start it and sign in first (web backend)\n";
      return 1;
    }
    Messaging::SendCommand cmd;
    cmd.backend = backend;
    cmd.to = parser.value(toOption);
    cmd.message = bodyText; // from --template, or --caption/--message
    cmd.file = absFile;
    if (!instance.sendMessage(Messaging::encodeSendCommand(cmd).toUtf8())) {
      err << "whatly --send: could not reach the running instance\n";
      return 1;
    }
    QTextStream(stdout) << "Sent to the running Whatly for delivery to "
                        << cmd.to << '\n';
    return 0;
  }

  // if secondary instance is invoked
  if (instance.isSecondary()) {
    if (SafeMode::isOn() || parser.isSet(selfTestOption)) {
      QTextStream(stderr) << "Whatly is already running. Quit it first.\n";
      return 1;
    }
    instance.sendMessage(instance.arguments().join(' ').toUtf8());
    qInfo().noquote() << QApplication::applicationDisplayName() +
                             " is already running with PID: " +
                             QString::number(instance.primaryPid()) +
                             " by USER:"
                      << instance.primaryUser();
    return 0;
  }

  // Recover a linked session from its snapshot if the profile was wiped by a
  // corrupt IndexedDB, and refresh the snapshot of any healthy one. Must run
  // before the first profile is created, while no database is open. See #43.
  SessionBackup::runStartupRecovery();

  // Initialise the single persistent WebEngine profile before any page is created.
  WebEngineProfileManager::instance();

  MainWindow whatly;
  if (parser.isSet(selfTestOption))
    startSelfTest(&whatly);

  // First-run spell-check dictionary fetch (issue #110). When the install ships
  // no dictionary, pull the one matching the system locale so a non-English user
  // is not left with a bundled en_US they never chose. Deferred to the event
  // loop so it never delays the window, and confined to the primary instance
  // (a secondary one has already returned above). It acts once and then, by its
  // own stop conditions, gets out of the way.
  auto *dictionaryBootstrap = new DictionaryBootstrap(&whatly);
  QTimer::singleShot(0, dictionaryBootstrap, &DictionaryBootstrap::start);

  // else
  QObject::connect(
      &instance, &SingleApplication::receivedMessage, &whatly,
      [&whatly, &secondaryInstanceCLIOptions](int instanceId,
                                               QByteArray message) {
        qInfo().noquote() << "Another instance with PID: " +
                                 QString::number(instanceId) +
                                 ", sent argument: " + message;
        QString messageStr = QString::fromUtf8(message);

        // A `--send` command arrives as a tagged JSON payload (not argv), so it
        // is decoded before the space-splitting parser below, which would
        // mangle a message containing spaces.
        Messaging::SendCommand sc;
        if (Messaging::decodeSendCommand(messageStr, &sc)) {
          qInfo() << "cmd:" << "SendMessage" << "backend"
                  << Messaging::backendName(sc.backend);
          whatly.commandSend(sc);
          return;
        }

        QCommandLineParser p;
        p.addOptions(secondaryInstanceCLIOptions);
        p.parse(QStringList(messageStr.split(" ")));

        if (p.isSet("s")) {
          qInfo() << "cmd:"
                  << "OpenAppSettings";
          whatly.alreadyRunning();
          whatly.showSettings(true);
          return;
        }

        if (p.isSet("l")) {
          qInfo() << "cmd:"
                  << "LockApp";
          whatly.alreadyRunning();
          if (!SettingsManager::instance()
                   .settings()
                   .value("asdfg")
                   .isValid()) {
            whatly.showNotification(
                QApplication::applicationDisplayName(),
                QObject::tr("App lock is not configured, \n"
                            "Please setup the password in the Settings "
                            "first."));
          } else {
            whatly.lockApp();
          }
          return;
        }

        if (p.isSet("i")) {
          qInfo() << "cmd:"
                  << "OpenAppAbout";
          whatly.alreadyRunning();
          whatly.showAbout();
          return;
        }

        if (p.isSet("open-scheduled")) {
          qInfo() << "cmd:"
                  << "OpenScheduledMessages";
          whatly.alreadyRunning();
          whatly.showScheduledMessages();
          return;
        }

        if (p.isSet("t")) {
          qInfo() << "cmd:"
                  << "ToggleAppTheme";
          whatly.alreadyRunning();
          whatly.toggleTheme();
          return;
        }

        if (p.isSet("r")) {
          qInfo() << "cmd:"
                  << "ReloadApp";
          whatly.alreadyRunning();
          whatly.doReload(false, true);
          return;
        }

        if (p.isSet("n")) {
          qInfo() << "cmd:"
                  << "OpenNewChatPrompt";
          whatly.alreadyRunning();
          whatly.newChat(); // TODO: invetigate the crash
          return;
        }

        if (p.isSet("w")) {
          qInfo() << "cmd:"
                  << "ShowAppWindow";
          whatly.alreadyRunning();
          whatly.show();
          return;
        }

        bool handledDeepLink = false;
        const QStringList tokens =
            messageStr.split(QRegularExpression(QStringLiteral("\\s+")),
                             Qt::SkipEmptyParts);
        for (const QString &tok : tokens) {
          if (parseDeepLink(tok).type != DeepLinkAction::None) {
            qInfo() << "cmd:" << "x-schema-handler";
            whatly.loadSchemaUrl(tok);
            handledDeepLink = true;
          }
        }
        if (!handledDeepLink) {
          whatly.alreadyRunning();
        }
      });

  foreach (QString argStr, instance.arguments()) {
    if (parseDeepLink(argStr).type != DeepLinkAction::None) {
      qInfo() << "cmd:" << "x-schema-handler";
      whatly.loadSchemaUrl(argStr);
    }
  }

  // Arm the start-up crash watch just before we commit to loading the page:
  // markStartupSucceeded() (on the first successful load) disarms it, so if the
  // process dies before that the next launch escalates to safer rendering.
  Performance::armStartupWatch();

  if (QSystemTrayIcon::isSystemTrayAvailable() &&
      SettingsManager::instance()
          .settings()
          .value("startMinimized", false)
          .toBool()) {
    whatly.runMinimized();
  } else {
    whatly.show();
  }

  // If we are here because a previous start crashed before the page loaded, let
  // the user know rendering was dialled back — and how to tune it — once the UI
  // is up. It self-heals: a clean load resets the level back to normal.
  if (Performance::recoveryLevel() > 0) {
    QTimer::singleShot(1500, &whatly, [&whatly] {
      whatly.showNotification(
          QApplication::applicationDisplayName(),
          QObject::tr("Recovered from a start-up crash by switching to safe "
                      "rendering. You can adjust this in Settings → "
                      "Performance."));
    });
  }

#ifdef Q_OS_UNIX
  // Quit gracefully on SIGTERM (a session manager, `kill`, or systemd) instead
  // of being torn down abruptly — a clean shutdown, and in a coverage build it
  // lets gcov flush on exit. The signal handler only pokes a socketpair; the
  // actual quit happens back in the event loop, which is the Qt-safe pattern.
  {
    static int sigFd[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, sigFd) == 0) {
      auto *sn = new QSocketNotifier(sigFd[1], QSocketNotifier::Read, &instance);
      QObject::connect(sn, &QSocketNotifier::activated, qApp,
                       [] { qApp->quit(); });
      struct sigaction sa;
      sa.sa_handler = [](int) {
        const char c = 1;
        const ssize_t r = ::write(sigFd[0], &c, 1);
        (void)r;
      };
      sigemptyset(&sa.sa_mask);
      sa.sa_flags = 0;
      ::sigaction(SIGTERM, &sa, nullptr);
    }
  }
#endif

#ifdef Q_OS_LINUX
  // A short beat after the window is shown, check whether the Wayland backing
  // store failed to get a renderer and, if so, relaunch once on XCB (issue #84).
  if (rhiWatchArmed)
    QTimer::singleShot(1500, &whatly,
                       [argc, argv]() { relaunchInXcbIfBlank(argc, argv); });
#endif

  return instance.exec();
}
