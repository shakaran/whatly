#ifndef WINDOWSUPDATE_H
#define WINDOWSUPDATE_H

#include "checkeddownload.h"

#include <QByteArray>
#include <QString>

// Updating the copy that the Windows .msi installed: download the new .msi, check
// it, install it and open Whatly again. The decisions are plain functions, so
// they are tested everywhere; only the last step needs Windows.
namespace WindowsUpdate {

using Installer = PublishedFile;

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

#endif // WINDOWSUPDATE_H
