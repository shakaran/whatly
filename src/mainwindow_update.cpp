// Updating the app and starting it again.
#include "mainwindow.h"

#include "appimagesignature.h"
#include "cloudapi.h"
#include "common.h"
#include "portable.h"
#include "settingsmanager.h"
#include "updatechecker.h"
#include "utils.h"

#include <QTemporaryDir>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QRegularExpression>
#include <QVarLengthArray>

#include <memory>

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <spawn.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

void MainWindow::checkForUpdatesInteractive() {
  // One-shot feedback for the outcomes the once-a-day background check leaves
  // silent. updateAvailable already fires its own rich notification (with the
  // self-update action where it applies), so it is left to the standing handler;
  // here it only tears the guard down. The guard is the connection context and
  // is deleted on the first result, so these do not leak into background checks.
  auto *guard = new QObject(this);
  connect(m_updateChecker, &UpdateChecker::upToDate, guard, [this, guard]() {
    QMessageBox::information(
        this, tr("Software update"),
        tr("Whatly is up to date (version %1).")
            .arg(QCoreApplication::applicationVersion()));
    guard->deleteLater();
  });
  connect(m_updateChecker, &UpdateChecker::checkFailed, guard,
          [this, guard](const QString &error) {
            QMessageBox::warning(
                this, tr("Software update"),
                tr("Could not check for updates: %1").arg(error));
            guard->deleteLater();
          });
  connect(m_updateChecker, &UpdateChecker::updateAvailable, guard,
          [guard](const QString &, const QString &) { guard->deleteLater(); });
  m_updateChecker->check(true); // force, ignoring the once-a-day throttle
}

void MainWindow::startAppImageSelfUpdate() {
  // Only ever offered for an AppImage with the tool present (see the update
  // notification), but re-check here so a stale action can never run the wrong
  // thing. The tool reads the update information embedded in the image and
  // fetches only the changed blocks over HTTPS from the GitHub release.
  const QString tool = Utils::appImageUpdateTool();
  const QString image = qEnvironmentVariable("APPIMAGE");
  if (!Utils::canOfferAppImageSelfUpdate(
          UpdateCheck::currentInstall() == UpdateCheck::Install::AppImage, tool,
          image))
    return;

  auto *dlg = new QProgressDialog(tr("Updating Whatly…"), tr("Cancel"), 0, 100,
                                  this);
  dlg->setWindowTitle(tr("Software update"));
  dlg->setWindowModality(Qt::WindowModal);
  dlg->setMinimumDuration(0);
  dlg->setAutoClose(false);
  dlg->setAutoReset(false);
  dlg->setValue(0);

  auto *proc = new QProcess(this);
  // --overwrite replaces the current image in place (written to a temp file and
  // renamed, so the mounted, running image is not corrupted mid-update).
  proc->setProgram(tool);
  proc->setArguments({QStringLiteral("--overwrite"), image});
  proc->setProcessChannelMode(QProcess::MergedChannels);

  connect(proc, &QProcess::readyReadStandardOutput, dlg, [proc, dlg]() {
    // appimageupdatetool prints running "..NN% done.." lines; lift the last
    // percentage on each chunk so the bar tracks it. If none is found the bar
    // simply holds, which is fine — it is a progress hint, not a contract.
    const QString out = QString::fromUtf8(proc->readAll());
    static const QRegularExpression pct(QStringLiteral("(\\d+)\\s*%"));
    int last = -1;
    for (auto it = pct.globalMatch(out); it.hasNext();)
      last = it.next().captured(1).toInt();
    if (last >= 0)
      dlg->setValue(qBound(0, last, 100));
  });

  connect(dlg, &QProgressDialog::canceled, proc, [proc]() { proc->kill(); });

  connect(proc, &QProcess::finished, this,
          [this, proc, dlg](int code, QProcess::ExitStatus status) {
            const bool canceled = dlg->wasCanceled();
            dlg->close();
            dlg->deleteLater();
            const bool ok =
                status == QProcess::NormalExit && code == 0 && !canceled;
            proc->deleteLater();
            if (canceled)
              return;
            if (!ok) {
              QMessageBox::warning(
                  this, tr("Software update"),
                  tr("The update could not be completed. You can download the "
                     "new version from the release page instead."));
              return;
            }

            // Verify the freshly-written image before offering to restart into
            // it (#85). appimageupdatetool --overwrite has already replaced the
            // on-disk image, keeping the previous one as <image>.zs-old, so a
            // rejected update can be rolled back; and the running process is
            // still the old, trusted image in memory, so refusing simply means
            // not restarting. The trusted key is the one compiled into this
            // build, never the incoming image's own key.
            const QString image = qEnvironmentVariable("APPIMAGE");
            const AppImageSignature::Result sig = AppImageSignature::verify(
                image, AppImageSignature::trustedPublicKey());
            if (sig == AppImageSignature::Result::Bad) {
              qWarning() << "[update] rejected: the downloaded image failed "
                            "signature verification";
              const QString backup = image + QStringLiteral(".zs-old");
              QString restored;
              if (QFile::exists(backup)) {
                QFile::remove(image);
                if (QFile::rename(backup, image))
                  restored = tr("The previous version has been restored.");
              }
              QMessageBox::critical(
                  this, tr("Software update"),
                  (tr("The downloaded update failed signature verification and "
                      "was not applied.") +
                   (restored.isEmpty() ? QString()
                                       : QLatin1Char(' ') + restored))
                      .trimmed());
              return;
            }
            if (sig == AppImageSignature::Result::Unsigned)
              qInfo() << "[update] image is unsigned; applying without "
                         "signature verification";

            // A signed image we could not check (no gpg, or an unreadable
            // image) is not evidence of tampering, so it is applied rather than
            // blocking users without gpg, but the prompt says so plainly.
            const QString restartMsg =
                sig == AppImageSignature::Result::CannotVerify
                    ? tr("Whatly was updated, but its signature could not be "
                         "verified. Restart now to use the new version?")
                    : tr("Whatly was updated. Restart now to use the new "
                         "version?");
            if (sig == AppImageSignature::Result::CannotVerify)
              qWarning() << "[update] could not verify the image signature; "
                            "applying with the user's confirmation";
            if (QMessageBox::question(this, tr("Software update"), restartMsg) ==
                QMessageBox::Yes)
              restartApp();
          });

  connect(proc, &QProcess::errorOccurred, this,
          [this, proc, dlg](QProcess::ProcessError) {
            if (proc->state() != QProcess::NotRunning)
              return; // finished() will handle a crash after a start
            dlg->close();
            dlg->deleteLater();
            QMessageBox::warning(this, tr("Software update"),
                                 tr("The update tool could not be started."));
            proc->deleteLater();
          });

  proc->start();
}

void MainWindow::offerInstallerUpdate(const QString &version, const QString &url) {
  QMessageBox box(QMessageBox::Question, tr("Software update"),
                  tr("Update to Whatly %1 now?").arg(version),
                  QMessageBox::NoButton, this);
  box.setInformativeText(
      tr("Whatly downloads the installer, checks that it is the published file, "
         "closes, and opens again when it has finished. Windows will ask for "
         "permission."));
  auto *update = box.addButton(tr("Update now"), QMessageBox::AcceptRole);
  auto *page = box.addButton(tr("See what's new"), QMessageBox::ActionRole);
  box.addButton(tr("Later"), QMessageBox::RejectRole);
  box.exec();
  if (box.clickedButton() == update)
    startInstallerUpdate();
  else if (box.clickedButton() == page)
    QDesktopServices::openUrl(QUrl(url));
}

void MainWindow::startInstallerUpdate() {
  const WindowsUpdate::Installer installer = m_updateChecker->installer();
  if (!installer.isValid())
    return;
  auto *dlg = new QProgressDialog(tr("Updating Whatly…"), tr("Cancel"), 0, 100, this);
  dlg->setWindowTitle(tr("Software update"));
  dlg->setWindowModality(Qt::WindowModal);
  dlg->setMinimumDuration(0);
  dlg->setAutoClose(false);
  dlg->setAutoReset(false);
  dlg->setAttribute(Qt::WA_DeleteOnClose);
  dlg->setValue(0);

  // In a folder of its own, which the script deletes once it is installed.
  const auto dir = std::make_shared<QTemporaryDir>();
  auto *download = new CheckedDownload(
      installer, dir->filePath(QStringLiteral("whatly.msi")), dlg);
  connect(download, &CheckedDownload::progress, dlg, &QProgressDialog::setValue);
  connect(dlg, &QProgressDialog::canceled, download, [dlg, download] {
    download->cancel();
    dlg->close();
  });
  connect(download, &CheckedDownload::failed, this, [this, dlg](bool damaged) {
    dlg->close();
    QMessageBox::warning(
        this, tr("Software update"),
        damaged ? tr("The downloaded file is not the one that was published, so it "
                     "was not installed.")
                : tr("The update could not be completed. You can download the "
                     "new version from the release page instead."));
  });
  connect(download, &CheckedDownload::ready, this,
          [this, dlg, dir, installer](const QString &file) {
            const bool started = WindowsUpdate::launch(file, installer.sha256);
            if (started)
              dir->setAutoRemove(false);
            dlg->close();
            if (started)
              quitApp();
            else
              QMessageBox::warning(this, tr("Software update"),
                                   tr("The update tool could not be started."));
          });
  download->start();
}

// Come back as the SAME program, launched the SAME way. programFile() rather
// than argv[0] (which can be a bare name found on PATH) or the running file
// (in an AppImage it goes away with this process, and the new one spun for ever
// looking for its libraries: #98), and the real
// argument list rather than a reconstruction of it, so --profile=work or a
// --send still means what it meant.
//
// The new process cannot simply be started and left to it: SingleApplication
// keys on the profile, so a second instance of the same account would hand its
// arguments to the one still running and exit — and then nothing would be left.
// It is handed the current process id instead and waits for it to go before
// claiming the key. Nothing is killed: this window closes through the ordinary
// quit path, which is also what writes the window layout out.
void MainWindow::restartApp() {
  QStringList args = QCoreApplication::arguments();
  if (!args.isEmpty())
    args.removeFirst(); // argv[0]
  args.removeIf([](const QString &a) {
    return a.startsWith(QLatin1String("--restart-wait="));
  });
  args << QStringLiteral("--restart-wait=%1")
              .arg(QCoreApplication::applicationPid());

  if (m_settingsWidget)
    m_settingsWidget->saveUiState();
  saveWindowLayout();
  SettingsManager::instance().settings().sync(); // the new process reads these

  const QString exePath = Portable::programFile();
  const auto failed = [this]() {
    // Nothing has been closed yet, so a failure here costs the user nothing
    // beyond the message.
    QMessageBox::warning(this, tr("Restart"),
                         tr("Whatly could not start a new instance, so it has "
                            "not closed this one. Please quit and reopen it."));
  };

#ifdef Q_OS_UNIX
  // Restart in place without QProcess::startDetached, which drops stdout/stderr
  // (the child lands on the controlling terminal): a run whose output was piped
  // to a log file stopped being logged the instant "Restart now" was pressed,
  // the worst moment to lose the log a bug report needs (#62). Both paths below
  // keep 0, 1 and 2 and drop every other descriptor, so the new process does not
  // inherit this one's sockets or profile locks.
  if (!QFileInfo(exePath).isExecutable()) {
    failed();
    return;
  }
  QList<QByteArray> argStore;
  argStore << exePath.toLocal8Bit();
  for (const QString &a : args)
    argStore << a.toLocal8Bit();
  QVarLengthArray<char *, 16> argv;
  for (QByteArray &a : argStore)
    argv.append(a.data());
  argv.append(nullptr);

#if defined(POSIX_SPAWN_SETSID) && defined(__GLIBC_PREREQ)
#if __GLIBC_PREREQ(2, 34)
#define WHATLY_POSIX_SPAWN_RESTART 1
#endif
#endif

#ifdef WHATLY_POSIX_SPAWN_RESTART
  // posix_spawn, not fork(): forking a live QtWebEngine (Chromium) process is
  // not fork-safe — Chromium's threads, locks and per-profile singleton are not
  // built to survive it — and doing so on a restart wedged the new instance at
  // ~100% CPU (#98). posix_spawn spawns a fresh process that execs at once,
  // without cloning this address space or running pthread_atfork handlers.
  // POSIX_SPAWN_SETSID gives it its own session so it outlives this instance;
  // addclosefrom_np drops descriptors 3+ (only the open ones, so a gap cannot
  // fail the spawn) while 0, 1 and 2 stay for the log.
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addclosefrom_np(&actions, 3);
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
  pid_t spawned = 0;
  const int rc = ::posix_spawn(&spawned, argStore.first().constData(), &actions,
                               &attr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  posix_spawnattr_destroy(&attr);
  if (rc != 0) {
    failed();
    return;
  }
#undef WHATLY_POSIX_SPAWN_RESTART
#else
  // Fallback for a libc without POSIX_SPAWN_SETSID / addclosefrom_np: the older
  // fork, setsid, fork, exec dance. A plain child stays in the dying parent's
  // session and is taken down with it, so it leaves that session (setsid) and is
  // orphaned onto init (the second fork) to survive. Only async-signal-safe
  // calls run between fork and exec.
  const pid_t child = ::fork();
  if (child < 0) {
    failed();
    return;
  }
  if (child == 0) {
    if (::setsid() < 0)
      ::_exit(127);
    const pid_t grandchild = ::fork();
    if (grandchild < 0)
      ::_exit(127);
    if (grandchild == 0) {
      bool closed = false;
#ifdef SYS_close_range
      closed = ::syscall(SYS_close_range, 3, ~0U, 0) == 0;
#endif
      if (!closed) {
        const long maxFd = ::sysconf(_SC_OPEN_MAX);
        for (int fd = 3; fd < int(maxFd > 0 ? maxFd : 4096); ++fd)
          ::close(fd);
      }
      ::execv(argStore.first().constData(), argv.data());
      ::_exit(127);
    }
    ::_exit(0); // the middle process has done its job; init adopts the grandchild
  }
  int status = 0;
  ::waitpid(child, &status, 0); // reap the middle process
#endif
#else
  if (!QProcess::startDetached(exePath, args)) {
    failed();
    return;
  }
#endif
  quitApp();
}
