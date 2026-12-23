#include "windowsupdate.h"
#include "appprofile.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>

namespace {
constexpr qint64 kMaxBytes = 1024LL * 1024 * 1024;

// A PowerShell string: nothing is expanded inside single quotes. It takes the
// typographic ones for quotes too.
QString quoted(const QString &s) {
  QString out;
  for (const QChar c : s) {
    out += c;
    if (c == QLatin1Char('\'') || (c >= QChar(0x2018) && c <= QChar(0x201B)))
      out += c;
  }
  return QLatin1Char('\'') + out + QLatin1Char('\'');
}
} // namespace

WindowsUpdate::Installer WindowsUpdate::installerFrom(const QByteArray &releaseJson) {
  const QJsonObject release = QJsonDocument::fromJson(releaseJson).object();
  const QString tag = release.value(QLatin1String("tag_name")).toString();
  static const QRegularExpression version(QStringLiteral("^v?(\\d+(?:\\.\\d+)+)$"));
  const auto match = version.match(tag);
  if (!match.hasMatch())
    return {};
  const QString name = QStringLiteral("whatly-%1-x64.msi").arg(match.captured(1));
  const QString expected =
      QStringLiteral("https://github.com/shakaran/whatly/releases/download/%1/%2")
          .arg(tag, name);
  const QJsonArray assets = release.value(QLatin1String("assets")).toArray();
  for (const QJsonValue &asset : assets) {
    if (asset[QLatin1String("name")].toString() != name)
      continue;
    static const QRegularExpression digest(
        QStringLiteral("^sha256:([0-9a-fA-F]{64})$"));
    const auto hash = digest.match(asset[QLatin1String("digest")].toString());
    const qint64 size = asset[QLatin1String("size")].toInteger();
    if (asset[QLatin1String("browser_download_url")].toString() != expected ||
        !hash.hasMatch() || size <= 0 || size > kMaxBytes)
      return {};
    return {QUrl(expected), hash.captured(1).toLower().toLatin1(), size};
  }
  return {};
}

bool WindowsUpdate::installedByMsi(bool registered, const QString &executable,
                                   const QString &programFiles) {
  return registered && !programFiles.isEmpty() &&
         QDir::fromNativeSeparators(executable)
                 .compare(QDir::fromNativeSeparators(programFiles) +
                              QLatin1String("/Whatly/whatly.exe"),
                          Qt::CaseInsensitive) == 0;
}

bool WindowsUpdate::installedByMsi() {
#ifdef Q_OS_WIN
  const QSettings key(QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\Whatly"),
                      QSettings::Registry64Format);
  return installedByMsi(key.contains(QStringLiteral("StartMenuShortcut")),
                        QCoreApplication::applicationFilePath(),
                        qEnvironmentVariable("ProgramW6432"));
#else
  return false;
#endif
}

QString WindowsUpdate::command(qint64 pid, const QString &msi,
                               const QByteArray &sha256, const QString &executable,
                               const QString &account) {
  QFile file(QStringLiteral(":/windows/update.ps1"));
  if (!file.open(QIODevice::ReadOnly))
    return QString();
  return QStringLiteral("& {%1\n} -OldPid %2 -Msi %3 -Sha256 %4 -Exe %5"
                        " -Account %6")
      .arg(QString::fromUtf8(file.readAll()), QString::number(pid),
           quoted(QDir::toNativeSeparators(msi)),
           quoted(QString::fromLatin1(sha256)),
           quoted(QDir::toNativeSeparators(executable)), quoted(account));
}

bool WindowsUpdate::launch(const QString &msi, const QByteArray &sha256) {
  const QString script = command(QCoreApplication::applicationPid(), msi, sha256,
                                 QCoreApplication::applicationFilePath(),
                                 AppProfile::id());
  if (script.isEmpty())
    return false;
  // By its full path, and from a folder that is not Whatly's, which has to be
  // free to be replaced.
  const QString root = qEnvironmentVariable("SystemRoot");
  return QProcess::startDetached(
      root + QStringLiteral("\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"),
      {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
       QStringLiteral("-WindowStyle"), QStringLiteral("Hidden"),
       QStringLiteral("-Command"), script},
      QDir::rootPath());
}
