#ifndef STORAGEINFO_H
#define STORAGEINFO_H

#include <QDateTime>
#include <QString>

// Small helpers for the storage manager: the on-disk size of a directory,
// human-readable byte formatter, and safe age-based cache pruning.
namespace StorageInfo {

// Total size in bytes of everything under `path` (recursive). 0 if it does not
// exist or is empty.
qint64 directorySize(const QString &path);

// Format a byte count as "1.5 MB", "820 KB", "0 B", … (binary units, 1 KB=1024).
QString humanReadable(qint64 bytes);

struct PruneResult {
  qint64 removedBytes = 0;
  int removedFiles = 0;
};

// Safety guard: only prune inside a directory that looks like a cache/temp
// location and never touch session stores (IndexedDB, Cookies, Local Storage).
bool isSafeCacheSubdir(const QString &path);

// Delete files inside `cacheDir` whose lastModified() is older than
// `maxAgeDays` days (only when maxAgeDays > 0 and isSafeCacheSubdir passes).
PruneResult pruneCacheOlderThan(
    const QString &cacheDir, int maxAgeDays,
    const QDateTime &now = QDateTime::currentDateTime());

// Persisted auto-prune retention in days (0 = disabled).
int autoPruneCacheDays();
void setAutoPruneCacheDays(int days);

} // namespace StorageInfo

#endif // STORAGEINFO_H
