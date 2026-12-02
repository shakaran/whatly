#include "storageinfo.h"

#include "settingsmanager.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

namespace StorageInfo {

qint64 directorySize(const QString &path) {
  qint64 total = 0;
  QDirIterator it(path, QDir::Files | QDir::NoSymLinks | QDir::Hidden,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    it.next();
    total += it.fileInfo().size();
  }
  return total;
}

QString humanReadable(qint64 bytes) {
  if (bytes < 0)
    bytes = 0;
  static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
  double v = double(bytes);
  int u = 0;
  while (v >= 1024.0 && u < 4) {
    v /= 1024.0;
    ++u;
  }
  // Whole number for bytes; one decimal for KB and up.
  if (u == 0)
    return QString::number(bytes) + QLatin1String(" B");
  return QString::number(v, 'f', 1) + QLatin1Char(' ') +
         QLatin1String(units[u]);
}

bool isSafeCacheSubdir(const QString &path) {
  const QString clean = QDir::cleanPath(path);
  if (clean.isEmpty() || clean == QLatin1String("/") ||
      clean == QDir::homePath())
    return false;
  const QString lower = clean.toLower();
  if (lower.contains(QLatin1String("indexeddb")) ||
      lower.contains(QLatin1String("local storage")) ||
      lower.contains(QLatin1String("session storage")) ||
      lower.contains(QLatin1String("cookies")))
    return false;
  return lower.contains(QLatin1String("cache")) ||
         lower.contains(QLatin1String("temp")) ||
         lower.contains(QLatin1String("tmp"));
}

PruneResult pruneCacheOlderThan(const QString &cacheDir, int maxAgeDays,
                                const QDateTime &now) {
  PruneResult res;
  if (maxAgeDays <= 0 || !isSafeCacheSubdir(cacheDir))
    return res;

  const QDateTime cutoff = now.addDays(-maxAgeDays);
  QDirIterator it(cacheDir, QDir::Files | QDir::NoSymLinks | QDir::Hidden,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    it.next();
    const QFileInfo fi = it.fileInfo();
    const QString lowerPath = fi.absoluteFilePath().toLower();
    if (lowerPath.contains(QLatin1String("indexeddb")) ||
        lowerPath.contains(QLatin1String("local storage")) ||
        lowerPath.contains(QLatin1String("session storage")) ||
        lowerPath.contains(QLatin1String("cookies")) ||
        fi.fileName() == QLatin1String("Preferences"))
      continue;
    if (fi.lastModified() < cutoff) {
      const qint64 sz = fi.size();
      if (QFile::remove(fi.absoluteFilePath())) {
        res.removedBytes += sz;
        ++res.removedFiles;
      }
    }
  }
  return res;
}

int autoPruneCacheDays() {
  return SettingsManager::instance()
      .settings()
      .value(QStringLiteral("storage/autoPruneCacheDays"), 0)
      .toInt();
}

void setAutoPruneCacheDays(int days) {
  SettingsManager::instance().settings().setValue(
      QStringLiteral("storage/autoPruneCacheDays"), qMax(0, days));
}

} // namespace StorageInfo
