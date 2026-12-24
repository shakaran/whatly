#include "backup.h"
#include "portable.h"
#include "appprofile.h"
#include "sealedfile.h"
#include "settingsmanager.h"
#include "secretstore.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>

namespace {
bool runTar(const QStringList &args, QString *error) {
  QProcess p;
  p.start(QStringLiteral("tar"), args);
  if (!p.waitForStarted(5000)) {
    if (error)
      *error = QObject::tr("Could not run 'tar'");
    return false;
  }
  p.waitForFinished(120000);
  if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
    if (error)
      *error = QString::fromUtf8(p.readAllStandardError()).trimmed();
    return false;
  }
  return true;
}

bool writeSealed(const QString &sourceDir, const QString &archive,
                 const QString &password, QString *error) {
  QSaveFile out(archive);
  if (!out.open(QIODevice::WriteOnly)) {
    if (error)
      *error = out.errorString();
    return false;
  }
  // Straight from tar into the cipher: no readable archive touches the disk.
  QProcess tar;
  tar.start(QStringLiteral("tar"),
            {QStringLiteral("-czf"), QStringLiteral("-"), QStringLiteral("-C"),
             sourceDir, QStringLiteral(".")});
  if (!tar.waitForStarted(5000)) {
    if (error)
      *error = QObject::tr("Could not run 'tar'");
    return false;
  }
  const SealedFile::Result r = SealedFile::seal(tar, out, password, error);
  tar.waitForFinished(5000);
  if (r != SealedFile::Result::Ok)
    return false;
  if (tar.exitStatus() != QProcess::NormalExit || tar.exitCode() != 0) {
    if (error)
      *error = QString::fromUtf8(tar.readAllStandardError()).trimmed();
    return false;
  }
  if (!out.commit()) {
    if (error)
      *error = out.errorString();
    return false;
  }
  return true;
}

// Where the WebEngine storage, and so the session, is: the user can move it to
// another disk, and on Windows it is not under AppDataLocation at all.
QString engineRoot() {
  const QString moved = SettingsManager::instance()
                            .settings()
                            .value(QStringLiteral("storage/dataDir"))
                            .toString();
  return moved.isEmpty() ? Portable::location(
                               QStandardPaths::AppLocalDataLocation)
                         : moved;
}
} // namespace

namespace Backup {

bool makeArchive(const QString &sourceDir, const QString &archive,
                 QString *error, const QString &password) {
  if (!QFileInfo::exists(sourceDir)) {
    if (error)
      *error = QObject::tr("Nothing to back up");
    return false;
  }
  const bool ok =
      password.isEmpty()
          ? runTar({QStringLiteral("-czf"), archive, QStringLiteral("-C"),
                    sourceDir, QStringLiteral(".")},
                   error)
          : writeSealed(sourceDir, archive, password, error);
  if (ok)
    QFile::setPermissions(archive, QFile::ReadOwner | QFile::WriteOwner);
  return ok;
}

bool extractArchive(const QString &archive, const QString &destDir,
                    QString *error, const QString &password) {
  if (!QDir().mkpath(destDir)) {
    if (error)
      *error = QObject::tr("Cannot create %1").arg(destDir);
    return false;
  }
  if (!SealedFile::isSealed(archive))
    return runTar(
        {QStringLiteral("-xzf"), archive, QStringLiteral("-C"), destDir}, error);

  QFile in(archive);
  QTemporaryFile plain;
  if (!in.open(QIODevice::ReadOnly) || !plain.open()) {
    if (error)
      *error = in.isOpen() ? plain.errorString() : in.errorString();
    return false;
  }
  const SealedFile::Result r = SealedFile::open(in, plain, password, error);
  if (r != SealedFile::Result::Ok) {
    if (error && r != SealedFile::Result::Failed)
      *error = QObject::tr("Wrong password, or the file is damaged.");
    return false;
  }
  if (!plain.flush()) {
    if (error)
      *error = plain.errorString();
    return false;
  }
  return runTar({QStringLiteral("-xzf"), plain.fileName(), QStringLiteral("-C"),
                 destDir},
                error);
}

bool copyDirRecursive(const QString &src, const QString &dst, QString *error) {
  QDir().mkpath(dst);
  QDirIterator it(src, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    it.next();
    const QString rel = QDir(src).relativeFilePath(it.filePath());
    const QString target = dst + QLatin1Char('/') + rel;
    if (it.fileInfo().isDir()) {
      if (!QDir().mkpath(target)) {
        if (error)
          *error = QObject::tr("Cannot create %1").arg(target);
        return false;
      }
    } else {
      QDir().mkpath(QFileInfo(target).absolutePath());
      QFile::remove(target); // overwrite
      if (!QFile::copy(it.filePath(), target)) {
        if (error)
          *error = QObject::tr("Cannot copy %1").arg(rel);
        return false;
      }
    }
  }
  return true;
}

bool exportProfile(const QString &archive, QString *error,
                   const QString &password) {
  QTemporaryDir staging;
  if (!staging.isValid()) {
    if (error)
      *error = QObject::tr("Cannot create a temporary directory");
    return false;
  }
  // Settings file → staging/whatly.conf
  const QString conf = SettingsManager::instance().settings().fileName();
  if (QFileInfo::exists(conf)) {
    const QString staged = staging.filePath(QStringLiteral("whatly.conf"));
    QFile::copy(conf, staged);
    // This computer's keyring does not travel with the archive.
    QSettings copy(staged, SettingsManager::instance().settings().format());
    SecretStore::copyPlain(SettingsManager::instance().settings(), copy);
  }
  // App data (WebEngine storage, custom css/js) → staging/appdata/
  const QString appData =
      Portable::location(QStandardPaths::AppDataLocation);
  if (QFileInfo::exists(appData) &&
      !copyDirRecursive(appData, staging.filePath(QStringLiteral("appdata")),
                        error))
    return false;
  // The session itself, when it is not already inside appData → staging/engine/
  if (QDir(engineRoot()) != QDir(appData)) {
    const QDir root(engineRoot());
    for (const QString &dir :
         root.entryList({QStringLiteral("QtWebEngine") + AppProfile::suffix() +
                         QLatin1Char('*')},
                        QDir::Dirs))
      if (!copyDirRecursive(root.filePath(dir),
                            staging.filePath(QStringLiteral("engine/") + dir),
                            error))
        return false;
  }
  return makeArchive(staging.path(), archive, error, password);
}

bool importProfile(const QString &archive, QString *error,
                   const QString &password) {
  QTemporaryDir staging;
  if (!staging.isValid()) {
    if (error)
      *error = QObject::tr("Cannot create a temporary directory");
    return false;
  }
  if (!extractArchive(archive, staging.path(), error, password))
    return false;
  // This computer's, not the one the archive was made on.
  const QString engine = engineRoot();
  QSettings &settings = SettingsManager::instance().settings();
  const QVariant dataDir = settings.value(QStringLiteral("storage/dataDir"));
  const QString conf = settings.fileName();
  const QString stagedConf = staging.filePath(QStringLiteral("whatly.conf"));
  if (QFileInfo::exists(stagedConf)) {
    QDir().mkpath(QFileInfo(conf).absolutePath());
    QFile::remove(conf);
    if (!QFile::copy(stagedConf, conf)) {
      if (error)
        *error = QObject::tr("Could not restore the settings file");
      return false;
    }
    if (dataDir.isValid())
      settings.setValue(QStringLiteral("storage/dataDir"), dataDir);
    else
      settings.remove(QStringLiteral("storage/dataDir"));
    settings.sync();
  }
  const QString stagedData = staging.filePath(QStringLiteral("appdata"));
  if (QFileInfo::exists(stagedData)) {
    const QString appData =
        Portable::location(QStandardPaths::AppDataLocation);
    if (!copyDirRecursive(stagedData, appData, error))
      return false;
  }
  const QString stagedEngine = staging.filePath(QStringLiteral("engine"));
  if (QFileInfo::exists(stagedEngine) &&
      !copyDirRecursive(stagedEngine, engine, error))
    return false;
  return true;
}

} // namespace Backup
