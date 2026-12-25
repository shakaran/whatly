#include "portable.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

static QString g_root;

QString Portable::rootFor(const QString &program) {
  if (program.isEmpty())
    return QString();
  const QFileInfo dir(QFileInfo(program).absolutePath() +
                      QStringLiteral("/whatly-portable"));
  return dir.isDir() && dir.isWritable() ? dir.absoluteFilePath() : QString();
}

QString Portable::programFrom(const QString &running, const QString &mount,
                              const QString &image) {
  // The variables may also be another AppImage's, inherited from it.
  if (image.isEmpty() || mount.isEmpty())
    return running;
  const QString real = QFileInfo(mount).canonicalFilePath();
  const bool inside =
      running.startsWith(mount + QLatin1Char('/')) ||
      (!real.isEmpty() && running.startsWith(real + QLatin1Char('/')));
  return inside ? image : running;
}

QString Portable::programFile() {
  const QString running = QCoreApplication::applicationFilePath();
#ifdef Q_OS_LINUX
  return programFrom(running, qEnvironmentVariable("APPDIR"),
                     qEnvironmentVariable("APPIMAGE"));
#else
  return running;
#endif
}

void Portable::init() {
  QString program;
#if defined(Q_OS_WIN)
  wchar_t path[32768];
  const DWORD n = GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
  program = QDir::fromNativeSeparators(QString::fromWCharArray(path, int(n)));
#elif defined(Q_OS_LINUX)
  program = programFrom(
      QFileInfo(QStringLiteral("/proc/self/exe")).symLinkTarget(),
      qEnvironmentVariable("APPDIR"), qEnvironmentVariable("APPIMAGE"));
#endif
  setRoot(rootFor(program));
}

void Portable::setRoot(const QString &root) {
  g_root = root;
  if (isActive())
    QDir().mkpath(location(QStandardPaths::RuntimeLocation));
}

QString Portable::root() { return g_root; }
bool Portable::isActive() { return !g_root.isEmpty(); }

QString Portable::location(QStandardPaths::StandardLocation type) {
  if (isActive()) {
    if (type == QStandardPaths::AppDataLocation ||
        type == QStandardPaths::AppLocalDataLocation)
      return g_root + QStringLiteral("/data");
    if (type == QStandardPaths::CacheLocation ||
        type == QStandardPaths::RuntimeLocation)
      return g_root + QStringLiteral("/cache");
  }
  return QStandardPaths::writableLocation(type);
}

QSettings *Portable::openSettings(const QString &organization, const QString &app) {
  return isActive() ? new QSettings(g_root + QLatin1Char('/') + app +
                                        QStringLiteral(".conf"),
                                    QSettings::IniFormat)
                    : new QSettings(QSettings::NativeFormat, QSettings::UserScope,
                                    organization, app);
}
