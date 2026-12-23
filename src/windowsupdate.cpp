#include "windowsupdate.h"
#include "appprofile.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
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

InstallerDownload::InstallerDownload(const WindowsUpdate::Installer &installer,
                                     QObject *parent)
    : QObject(parent), m_installer(installer),
      m_dir(std::make_unique<QTemporaryDir>()),
      m_net(new QNetworkAccessManager(this)) {}

InstallerDownload::~InstallerDownload() { cancel(); }

void InstallerDownload::keep() { m_dir->setAutoRemove(false); }

void InstallerDownload::cancel() {
  if (!m_reply)
    return;
  disconnect(m_reply, nullptr, this, nullptr);
  m_reply->abort();
  m_reply->deleteLater();
  m_reply = nullptr;
  m_file.close();
}

void InstallerDownload::start() {
  m_file.setFileName(m_dir->filePath(QStringLiteral("whatly.msi")));
  if (!m_dir->isValid() || !m_file.open(QIODevice::WriteOnly)) {
    emit failed(false);
    return;
  }
  QNetworkRequest request(m_installer.url);
  request.setHeader(QNetworkRequest::UserAgentHeader, QByteArrayLiteral("Whatly"));
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::NoLessSafeRedirectPolicy);
  request.setTransferTimeout(60000); // without any progress
  m_reply = m_net->get(request);
  connect(m_reply, &QNetworkReply::readyRead, this, [this] {
    const QByteArray data = m_reply->readAll();
    m_hash.addData(data);
    if (m_file.write(data) != data.size() || m_file.size() > m_installer.size) {
      m_writeError = m_file.size() <= m_installer.size;
      m_reply->abort();
      return;
    }
    emit progress(int(m_file.size() * 100 / m_installer.size));
  });
  connect(m_reply, &QNetworkReply::finished, this, &InstallerDownload::finish);
}

void InstallerDownload::finish() {
  const bool tooLong = m_file.size() > m_installer.size;
  const bool ok = m_reply->error() == QNetworkReply::NoError;
  m_reply->deleteLater();
  m_reply = nullptr;
  const bool written = m_file.flush() && !m_writeError;
  m_file.close();
  if (tooLong)
    emit failed(true);
  else if (!ok || !written)
    emit failed(false);
  else if (m_hash.result().toHex() != m_installer.sha256)
    emit failed(true);
  else
    emit ready(m_file.fileName());
}
