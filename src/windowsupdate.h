#ifndef WINDOWSUPDATE_H
#define WINDOWSUPDATE_H

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QUrl>

#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

// Updating the copy that the Windows .msi installed: download the new .msi, check
// it, install it and open Whatly again. The decisions are plain functions, so
// they are tested everywhere; only the last step needs Windows.
namespace WindowsUpdate {

struct Installer {
  QUrl url;
  QByteArray sha256; // 64 lower-case hex digits
  qint64 size = 0;
  bool isValid() const { return url.isValid(); }
};

// The .msi of the release that GitHub's JSON describes. Not valid unless it comes
// from this project's own downloads over HTTPS and GitHub gives its SHA-256.
Installer installerFrom(const QByteArray &releaseJson);

// Whether the running program is the one the .msi installed, and not the .zip.
bool installedByMsi(bool registered, const QString &executable,
                    const QString &programFiles);
bool installedByMsi(); // the same, for this process

// The -Command argument for powershell.exe: update.ps1 with these values.
QString command(qint64 pid, const QString &msi, const QByteArray &sha256,
                const QString &executable, const QString &account);
// Start it, detached. Whatly has to close straight after.
bool launch(const QString &msi, const QByteArray &sha256);

} // namespace WindowsUpdate

// Downloads an installer into a folder of its own and checks it.
class InstallerDownload : public QObject {
  Q_OBJECT
public:
  explicit InstallerDownload(const WindowsUpdate::Installer &installer,
                             QObject *parent = nullptr);
  ~InstallerDownload() override;
  void start();
  void cancel();
  // Leave the file on disk when this object goes, for the installer.
  void keep();

signals:
  void progress(int percent);
  void ready(const QString &file);
  // `damaged` when it arrived whole but is not the file that was published.
  void failed(bool damaged);

private:
  void finish();
  WindowsUpdate::Installer m_installer;
  std::unique_ptr<QTemporaryDir> m_dir;
  QFile m_file;
  QCryptographicHash m_hash{QCryptographicHash::Sha256};
  QNetworkAccessManager *m_net;
  QNetworkReply *m_reply = nullptr;
  bool m_writeError = false;
};

#endif // WINDOWSUPDATE_H
