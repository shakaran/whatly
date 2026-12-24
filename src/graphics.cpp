#include "graphics.h"

#include "performance.h"
#include "safemode.h"

#include <QByteArray>
#include <QDebug>
#include <QList>

#ifdef Q_OS_LINUX
#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QQuickWindow>

#include <cerrno>
#include <cstdlib>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

bool g_software = false;
bool g_setXcbIntegration = false;
bool g_userChosePlatform = false;

#ifdef Q_OS_LINUX
constexpr unsigned kProbeSeconds = 8;
const char kXcbTried[] = "WHATLY_XCB_FALLBACK";
const char kForceSoftware[] = "WHATLY_SOFTWARE_RENDERING";

bool userChoseRenderer() {
  for (const char *name :
       {"QT_QUICK_BACKEND", "QSG_RHI_BACKEND", "QT_XCB_GL_INTEGRATION"})
    if (!qEnvironmentVariableIsEmpty(name))
      return true;
  return false;
}

// In a child process, because a broken driver does not return an error: it
// aborts, crashes or hangs. This is the same path Qt takes for the real window.
bool openGLWorks(char *program) {
  const pid_t child = ::fork();
  if (child < 0)
    return true; // cannot tell; start as always
  if (child == 0) {
    ::alarm(kProbeSeconds);           // a hang ends as a failure
    ::prctl(PR_SET_DUMPABLE, 0);      // a crash here is an answer, not a report
    if (const int null = ::open("/dev/null", O_RDWR); null >= 0) {
      ::dup2(null, 1);
      ::dup2(null, 2);
    }
    // This is not the application: stay out of the session manager, leave the
    // activation token to the real window and skip the desktop theme.
    ::unsetenv("SESSION_MANAGER");
    ::unsetenv("XDG_ACTIVATION_TOKEN");
    ::unsetenv("DESKTOP_STARTUP_ID");
    ::setenv("QT_QPA_PLATFORMTHEME", "generic", 1);
    int argc = 1;
    char *argv[] = {program, nullptr};
    QGuiApplication app(argc, argv);
    QOffscreenSurface surface;
    surface.create();
    QOpenGLContext context;
    const bool ok = context.create() && context.makeCurrent(&surface);
    ::_exit(ok ? 0 : 1);
  }
  int status = 0;
  while (::waitpid(child, &status, 0) < 0)
    if (errno != EINTR)
      return true;
  return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// Qt's Wayland and X11 plugins, and Chromium, load the driver even to draw in
// software, and one that crashes when it is loaded would still end the program.
// libEGL reads its list of drivers once, on the first call: make that call here
// with an empty list. The variable is put back at once, so that a program
// started from Whatly still finds the driver.
void keepDriverOut() {
  const char name[] = "__EGL_VENDOR_LIBRARY_FILENAMES";
  const bool had = qEnvironmentVariableIsSet(name);
  const QByteArray before = qgetenv(name);
  qputenv(name, "/dev/null");
  if (void *egl = ::dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL)) {
    using QueryString = const char *(*)(void *, int);
    constexpr int kExtensions = 0x3055; // EGL_EXTENSIONS, of no display
    if (auto query =
            reinterpret_cast<QueryString>(::dlsym(egl, "eglQueryString")))
      query(nullptr, kExtensions);
    // Not closed: the empty list lives as long as the library does.
  }
  if (had)
    qputenv(name, before);
  else
    qunsetenv(name);
}

void useSoftware() {
  g_software = true;
  keepDriverOut();
  QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
  // On X11, Qt aborts if it is asked for a context and GLX does not work.
  if (qEnvironmentVariableIsEmpty("QT_XCB_GL_INTEGRATION")) {
    qputenv("QT_XCB_GL_INTEGRATION", "none");
    g_setXcbIntegration = true;
  }
}

QList<QByteArray> g_restartArgs;

void restartNow() {
  if (g_restartArgs.isEmpty())
    return;
  QList<char *> argv;
  for (QByteArray &a : g_restartArgs)
    argv.append(a.data());
  argv.append(nullptr);
  // Nothing that this run had open may reach the next one.
  for (int fd = 3, last = int(::sysconf(_SC_OPEN_MAX)); fd < qMin(last, 65536);
       ++fd)
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
  ::execv("/proc/self/exe", argv.data());
}
#endif

} // namespace

namespace Graphics {

bool isSoftware() { return g_software; }

bool opensWindow(int argc, char *argv[]) {
  for (int i = 1; i < argc; ++i)
    for (const char *answer : {"--unread", "--send", "--help", "-h",
                               "--help-all", "--version", "-v"})
      if (qstrcmp(argv[i], answer) == 0)
        return false;
  return true;
}

void prepare(int argc, char *argv[]) {
#ifdef Q_OS_LINUX
  // Registered this early so that it runs last, once the settings are written.
  std::atexit(restartNow);
  const QByteArray platform = qgetenv("QT_QPA_PLATFORM");
  g_userChosePlatform = !platform.isEmpty();
  if (platform.startsWith("offscreen") || platform.startsWith("minimal"))
    return; // nothing is shown
  if (userChoseRenderer() || !opensWindow(argc, argv))
    return;
  if (qgetenv(kForceSoftware) == "1") {
    qWarning("whatly: drawing without OpenGL, as asked");
    useSoftware();
  } else if (SafeMode::isOn()) {
    useSoftware();
  } else if (Performance::recoveryLevel() > 0) {
    qWarning("whatly: the last start did not finish; drawing without OpenGL");
    useSoftware();
  } else if (!openGLWorks(argv[0])) {
    qWarning("whatly: OpenGL does not work on this system; drawing without it. "
             "In a Flatpak, `flatpak update` installs the driver that it needs.");
    useSoftware();
  }
#else
  Q_UNUSED(argc)
  Q_UNUSED(argv)
#endif
}

void cleanEnvironment() {
#ifdef Q_OS_LINUX
  if (g_setXcbIntegration) {
    // Qt reads the variable the first time that something asks about OpenGL, not
    // when it starts, so ask before taking it away.
    QOpenGLContext::supportsThreadedOpenGL();
    qunsetenv("QT_XCB_GL_INTEGRATION");
  }
#endif
  g_setXcbIntegration = false;
}

Fallback nextFallback(const FallbackInput &in) {
  // XCB first, because it keeps OpenGL: that is what issue #84 needs.
  if (in.waylandSession && in.hasX11 && !in.userChosePlatform && !in.triedXcb &&
      !in.software)
    return Fallback::Xcb;
  if (!in.software && !in.userChoseRenderer)
    return Fallback::Software;
  return Fallback::None; // nothing left to try, so never a loop
}

Fallback nextFallback() {
#ifdef Q_OS_LINUX
  FallbackInput in;
  in.triedXcb = qgetenv(kXcbTried) == "1";
  in.userChosePlatform = g_userChosePlatform;
  in.userChoseRenderer = userChoseRenderer();
  in.waylandSession = !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") ||
                      qgetenv("XDG_SESSION_TYPE") == "wayland";
  in.hasX11 = !qEnvironmentVariableIsEmpty("DISPLAY");
  in.software = g_software;
  return nextFallback(in);
#else
  return Fallback::None;
#endif
}

void restartAtExit(int argc, char *argv[], Fallback how) {
#ifdef Q_OS_LINUX
  if (how == Fallback::None)
    return;
  if (how == Fallback::Xcb) {
    qputenv("QT_QPA_PLATFORM", "xcb");
    qputenv(kXcbTried, "1");
  } else {
    qputenv(kForceSoftware, "1");
  }
  g_restartArgs.clear();
  for (int i = 0; i < argc; ++i)
    if (qstrncmp(argv[i], "--restart-wait=", 15) != 0) // from an older restart
      g_restartArgs.append(QByteArray(argv[i]));
#else
  Q_UNUSED(argc)
  Q_UNUSED(argv)
  Q_UNUSED(how)
#endif
}

} // namespace Graphics
