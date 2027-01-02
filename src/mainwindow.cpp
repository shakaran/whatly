// Core MainWindow: constructor, lifecycle events, settings UI, notifications,
// zoom, and navigation helpers.
// WebEngine, tray, and lock logic live in mainwindow_webengine/tray/lock.cpp.
#include "mainwindow.h"
#include "portable.h"
#include "appprofile.h"

#include <QSessionManager>
#include <QStackedWidget>
#include <QStyleHints>
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusVariant>
#endif

#include "about.h"
#include "common.h"
#include "globalshortcut.h"
#include "mprisplayer.h"
#include "storageinfo.h"
#include "linkeddevicename.h"
#include "rateapp.h"
#include "theme.h"
#include "chattheme.h"
#include "chatwallpaper.h"
#include "customcss.h"
#include "customjs.h"
#include "diagnostics.h"
#include "mediafetch.h"
#include "typingprobe.h"
#include "debuglog.h"
#include "setupwizard.h"
#include "customtitlebar.h"
#include "updatechecker.h"
#include "focusmode.h"
#include "hdmedia.h"
#include "undosend.h"

#include <QTimer>
#include <utility>
#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QMessageBox>
#include "utils.h"
#include "chatliststrip.h"
#include "chatnav.h"
#include "chatreader.h"
#include "privacyblur.h"
#include "localapi.h"
#include "webfont.h"
#include "mutedstatus.h"
#include "scheduledmessages.h"
#include "detachedaccountwindow.h"
#include "scheduledmessagesdialog.h"
#include "webengineprofilemanager.h"
#include "webview.h"
#include "webtweaks.h"

extern double defaultZoomFactorMaximized;
extern int    defaultAppAutoLockDuration;
extern bool   defaultAppAutoLock;

// ── Constructor / destructor ──────────────────────────────────────────────────

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
#ifdef Q_OS_LINUX
      m_notifier(kAppDisplayName, this),
#endif
      m_trayIconNormal(themeIcon("whatly-tray", ":/icons/app/notification/whatly-notify.png")) {

  setObjectName("MainWindow");
  // No application name in here: Qt appends it to every window title at the
  // platform layer, so a title that carried one too would read "Whatly … Whatly"
  // in the system's title bar, the task list and Alt-Tab alike. What a bar of
  // ours writes is CustomTitleBar::barTitle(), which puts the name back exactly
  // once, because there no platform is going to.
  setWindowTitle(AppProfile::label().trimmed());
  setWindowIcon(appWindowIcon());
  // Optional client-side decoration: drop the native frame so buildAccountArea
  // can add its own title bar. Off by default, so nothing changes for anyone who
  // has not opted in.
  if (CustomTitleBar::isEnabled())
    setWindowFlag(Qt::FramelessWindowHint, true);
  applyMinimumSize();
  restoreMainWindow();
  createActions();
  createTrayIcon();

  // Scheduled messages: the manager persists and times the queue; when a
  // message comes due it asks here to drive the page. Created before the web
  // engine so installPageBridge can wire the result callback to it.
  m_scheduledMessages = new ScheduledMessages(this);
  connect(m_scheduledMessages, &ScheduledMessages::sendRequested, this,
          [this](const QString &id, const QString &number, const QString &text) {
            if (m_webEngine && m_webEngine->page())
              m_webEngine->page()->runJavaScript(
                  ScheduledMessages::startJobScript(id, number, text));
            else
              m_scheduledMessages->reportResult(id, false,
                                                ScheduledMessages::kNoWindow);
          });
  connect(m_scheduledMessages, &ScheduledMessages::failed, this,
          [this](const QString &to, const QString &error, bool maybeSent) {
            if (m_systemTrayIcon && QSystemTrayIcon::supportsMessages())
              m_systemTrayIcon->showMessage(
                  maybeSent ? tr("Check whether this scheduled message was sent")
                            : tr("Scheduled message not sent"),
                  to + QLatin1Char('\n') + error, windowIcon(), 15000);
          });
  connect(m_scheduledMessages, &ScheduledMessages::reminderDue, this,
          [this](const QString &, const QString &name, const QString &text,
                 const QString &account) {
            const QString title =
                name.isEmpty() ? tr("Reminder") : tr("Reminder: %1").arg(name);
            if (m_systemTrayIcon && QSystemTrayIcon::supportsMessages())
              m_systemTrayIcon->showMessage(title, text, windowIcon(), 15000);
            // A reply reminder (snooze a chat) names the chat: reopen it so it is
            // waiting when the user returns. A no-op if that chat is not listed.
            if (name.isEmpty())
              return;
            // In its own account. Reminders made before that was recorded, or
            // by hand, use the one on screen.
            const int i = account.isNull() ? accountIndexForView(m_webEngine)
                                           : accountIndexForId(account);
            if (i < 0)
              return;
            if (QWebEnginePage *page = pageOf(m_accounts[i]);
                page && m_accounts[i].ready) {
              page->runJavaScript(ChatNav::openChatByNameScript(name));
            } else {
              m_pendingChatAccount = m_accounts[i].id;
              m_pendingChatName = name;
            }
          });

  connect(qApp, &QCoreApplication::aboutToQuit, this, &MediaFetch::removeSavedVideos);
  createWebEngine();
  initSettingWidget();
  initRateWidget();
  QApplication::processEvents();
  tryLock();
  updateWindowTheme();
  initAutoLock();

  // Warn (once, shortly after the window is up) if the data folder's disk is
  // nearly full — a truncated LevelDB write there corrupts WhatsApp Web's
  // storage and forces a re-link. The warning offers to move the folder.
  QTimer::singleShot(2000, this, &MainWindow::checkStorageSpace);

  // Local HTTP API (opt-in, loopback only): lets other programs on this machine
  // send through the running instance, the HTTP counterpart of `whatly --send`.
  m_localApi = new LocalApiServer(this);
  connect(m_localApi, &LocalApiServer::sendRequested, this,
          &MainWindow::commandSend);
  connect(m_localApi, &LocalApiServer::webhookMessageReceived, this,
          &MainWindow::handleCloudIncoming);
  m_chatReader = new ChatReader(this);
  m_localApi->setReadHandler([this](const LocalApi::ReadCommand &cmd,
                                    const LocalApi::ReadReply &reply) {
    // The app lock hides the chats from whoever is at the screen; it has to hide
    // them from other programs too.
    if (m_lockWidget && m_lockWidget->getIsLocked())
      return reply(423, LocalApi::jsonField(QStringLiteral("error"),
                                            QStringLiteral("Whatly is locked.")));
    m_chatReader->read(m_webEngine ? m_webEngine->page() : nullptr, cmd, reply);
  });
  m_localApi->setEventsAllowed(
      [this] { return !(m_lockWidget && m_lockWidget->getIsLocked()); });
  m_localApi->setProposeHandler([this](const LocalApi::ProposeCommand &cmd,
                                       const LocalApi::ReadReply &reply) {
    proposeMessage(cmd, reply);
  });
  startLocalApi();

  // Follow the desktop's light/dark preference, live, when the setting is on.
  // The portal's SettingChanged signal is what actually fires on GNOME (Qt's
  // colorSchemeChanged does not here); keep the Qt signal too for desktops where
  // it is the one that works.
#ifdef Q_OS_LINUX
  QDBusConnection::sessionBus().connect(
      QStringLiteral("org.freedesktop.portal.Desktop"),
      QStringLiteral("/org/freedesktop/portal/desktop"),
      QStringLiteral("org.freedesktop.portal.Settings"),
      QStringLiteral("SettingChanged"), this,
      SLOT(onPortalSettingChanged(QString, QString, QDBusVariant)));

  // Lock Whatly when the desktop session locks (freedesktop + GNOME savers).
  for (const QString &iface : {QStringLiteral("org.freedesktop.ScreenSaver"),
                               QStringLiteral("org.gnome.ScreenSaver")}) {
    QDBusConnection::sessionBus().connect(
        QString(), QString(), iface, QStringLiteral("ActiveChanged"), this,
        SLOT(onScreenSaverActiveChanged(bool)));
  }
#endif
  connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this,
          [this](Qt::ColorScheme) { applySystemThemeIfEnabled(); });
  applySystemThemeIfEnabled();

  // When the desktop session is ending (log out, reboot, shutdown) the window
  // gets a close event just like the user pressing X — and minimize-to-tray
  // used to veto it, which the session manager reads as "this app refused to
  // close" and stalls the logout (reported on KDE). Treat a session-manager
  // close as a real quit: mark it so closeEvent accepts instead of hiding.
  connect(qApp, &QGuiApplication::commitDataRequest, this,
          [this](QSessionManager &) { m_isQuitting = true; });

#ifdef Q_OS_LINUX
  // System-wide Ctrl+Alt+W to bring the window to the front from anywhere. It
  // goes through the desktop portal (which works on Wayland and X11), falling
  // back to a raw X11 grab; if neither is available, a `whatly -w` desktop
  // shortcut is the alternative.
  m_globalShortcut = new GlobalShortcut(this);
  if (m_globalShortcut->tryRegister()) {
    connect(m_globalShortcut, &GlobalShortcut::activated, this,
            [this](const QString &id) {
              if (id == QLatin1String("quick-compose")) {
                showQuickCompose();
                return;
              }
              if (id == QLatin1String("hide-all")) {
                toggleBossHide();
                return;
              }
              // The last window used, not this one: the shortcut means "show me
              // Whatly", and which window happens to own the tray icon is not
              // something the user should be made aware of.
              m_bossHidden = false; // showing a window re-enables message popups
              bringForward(frontWindow());
            });
  } else {
    qInfo() << "No global-shortcut backend available; bind a desktop shortcut "
               "to `whatly -w` to raise the window.";
  }

  m_mpris = new MprisPlayer(this);
  if (m_mpris->tryRegister()) {
    connect(m_mpris, &MprisPlayer::playPauseRequested, this, [this]() {
      if (m_webEngine && m_webEngine->page())
        m_webEngine->page()->runJavaScript(MprisPlayer::playPauseScript());
    });
    connect(m_mpris, &MprisPlayer::playRequested, this, [this]() {
      if (m_webEngine && m_webEngine->page())
        m_webEngine->page()->runJavaScript(MprisPlayer::playLastScript());
    });
    auto pauseFn = [this]() {
      if (m_webEngine && m_webEngine->page())
        m_webEngine->page()->runJavaScript(MprisPlayer::pauseAllScript());
    };
    connect(m_mpris, &MprisPlayer::pauseRequested, this, pauseFn);
    connect(m_mpris, &MprisPlayer::stopRequested, this, pauseFn);
    connect(m_mpris, &MprisPlayer::raiseRequested, this, [this]() {
      m_bossHidden = false;
      bringForward(frontWindow());
    });
  }
#endif

  // Once-a-day update check (opt-out), deferred so it never delays startup.
  m_updateChecker = new UpdateChecker(this);

  if (StorageInfo::autoPruneCacheDays() > 0) {
    QTimer::singleShot(5000, this, []() {
      const int days = StorageInfo::autoPruneCacheDays();
      if (days > 0) {
        StorageInfo::pruneCacheOlderThan(
            QWebEngineProfile::defaultProfile()->cachePath(), days);
      }
    });
  }
  connect(m_updateChecker, &UpdateChecker::updateAvailable, this,
          [this](const QString &version, const QString &url) {
            // What to advise depends on who owns the update. Telling someone on
            // a Flatpak or a distribution package to go and download a build is
            // wrong: their package manager does it, and a sandboxed application
            // cannot replace itself anyway. The click still opens the release
            // page in every case, because the notes are worth reading wherever
            // the new version will come from.
            // The AppImage can update itself in place when appimageupdatetool is
            // present (issue #85): offer it as an action rather than leaving the
            // user to find, install and run a separate tool.
            const bool canSelfUpdate = Utils::canOfferAppImageSelfUpdate(
                UpdateCheck::currentInstall() == UpdateCheck::Install::AppImage,
                Utils::appImageUpdateTool(), qEnvironmentVariable("APPIMAGE"));
            QString advice;
            switch (UpdateCheck::currentInstall()) {
            case UpdateCheck::Install::Flatpak:
              advice = tr("Whatly %1 is available. Update it through Flathub or "
                          "your software centre.");
              break;
            case UpdateCheck::Install::DistroPackage:
              advice =
                  tr("Whatly %1 is available. Update it with your package "
                     "manager.");
              break;
            case UpdateCheck::Install::AppImage:
              advice = canSelfUpdate
                           ? tr("Whatly %1 is available. Choose Update now to "
                                "fetch just the parts that changed and update "
                                "in place.")
                           : tr("Whatly %1 is available. This AppImage can "
                                "update itself in place with AppImageUpdate, "
                                "fetching only the parts that changed.");
              break;
            case UpdateCheck::Install::Unknown:
              // Kept word for word: it already has its translations.
              advice =
                  tr("Whatly %1 is available. Click to open the download page.");
              break;
            }
            const bool canInstall = m_updateChecker->installer().isValid() &&
                                    WindowsUpdate::installedByMsi();
            if (canInstall)
              advice = tr("Whatly %1 is available. Click to update.");
#ifdef Q_OS_LINUX
            // Route through libnotify with a registered "open" action, exactly
            // like message notifications do. QSystemTrayIcon::showMessage
            // registers no action, so on KDE (and any freedesktop server) a
            // click on the notification body invokes nothing and does nothing —
            // that was issue #74. libnotify's actionInvoked does fire. This also
            // avoids the tray messageClicked path that the code itself warns
            // against on Linux (see mainwindow_tray.cpp).
            auto ntf = m_notifier.createNotification(tr("Update available"),
                                                     advice.arg(version), kAppId);
            ntf->setTimeout(15000);
            ntf->addAction("open", tr("Open"));
            // The in-place updater, only when the AppImage really can run it.
            if (canSelfUpdate)
              ntf->addAction("update", tr("Update now"));
            ntf->setHintString("image-path", kAppId);
            ntf->setHintString("desktop-entry", kAppId);
            ntf->setHint("image-data",
                         notificationImageHint(QPixmap(":/icons/app/icon-256.png")));
            const QString openUrl = url;
            QObject::connect(ntf.get(), &Notification::Event::actionInvoked, this,
                             [this, openUrl](const QString &action) {
                               if (action == "open")
                                 QDesktopServices::openUrl(QUrl(openUrl));
                               else if (action == "update")
                                 startAppImageSelfUpdate();
                             });
            ntf->show();
#else
            if (m_systemTrayIcon && QSystemTrayIcon::supportsMessages())
              m_systemTrayIcon->showMessage(tr("Update available"),
                                            advice.arg(version), windowIcon(),
                                            15000);
            m_pendingUpdateUrl = url;
            m_pendingUpdateVersion = canInstall ? version : QString();
#endif
          });
#ifndef Q_OS_LINUX
  // Windows/macOS: the tray toast has no action buttons, so a click on the body
  // (QSystemTrayIcon::messageClicked) is how the release page is opened. On
  // Linux this path is deliberately not used — see the libnotify branch above.
  connect(m_systemTrayIcon, &QSystemTrayIcon::messageClicked, this, [this]() {
    if (!m_pendingUpdateUrl.isEmpty()) {
      const QString url = std::exchange(m_pendingUpdateUrl, QString());
      if (m_pendingUpdateVersion.isEmpty())
        QDesktopServices::openUrl(QUrl(url));
      else
        offerInstallerUpdate(m_pendingUpdateVersion, url);
    }
  });
#endif
  QTimer::singleShot(4000, this, [this]() { m_updateChecker->check(false); });

  const auto explainPortable = [this] {
    if (Portable::isActive() &&
        !SettingsManager::instance().settings().value("portable/explained").toBool()) {
      auto *note = new QMessageBox(
          QMessageBox::Information, tr("Portable mode"),
          tr("Whatly keeps everything in this folder:\n%1\n\nWhoever has the folder "
             "can open your WhatsApp session. The app lock does not encrypt it, so "
             "keep it on an encrypted drive, and unlink the device from your phone if "
             "you lose it.").arg(QDir::toNativeSeparators(Portable::root())),
          QMessageBox::Ok, this);
      note->setAttribute(Qt::WA_DeleteOnClose);
      connect(note, &QDialog::finished, this, [] {
        SettingsManager::instance().settings().setValue("portable/explained", true);
      });
      note->open();
    }
  };

  // First-run wizard: shown once, after the window is up, and only when it has
  // not been completed for this account. Deferred to the event loop so the main
  // window paints behind it first.
  if (!SetupWizard::isCompleted()) {
    QTimer::singleShot(0, this, [this, explainPortable]() {
      auto *wizard = new SetupWizard(this);
      wizard->setAttribute(Qt::WA_DeleteOnClose);
      // Mark completed even if dismissed, so it does not reappear every launch.
      connect(wizard, &QDialog::rejected, this, []() {
        SetupWizard::markCompleted();
      });
      connect(wizard, &QDialog::finished, this, explainPortable);
      wizard->show();
    });
  } else {
    QTimer::singleShot(0, this, explainPortable);
  }
}

MainWindow::~MainWindow() {
  // A page answers every question still pending when it is destroyed. Destroy
  // them now, while this window still has what those answers use: left to the
  // base class, they arrived with the members already gone and crashed the exit.
  for (int i = 0; i < m_accounts.size(); ++i)
    unloadAccount(i);
  // The separate windows have no parent to delete them.
  const QList<QWidget *> windows = allWindows();
  for (QWidget *w : windows)
    if (w != this)
      delete w;
}

// ── Settings widget ───────────────────────────────────────────────────────────

void MainWindow::initSettingWidget() {
  int screenNumber = qApp->screens().indexOf(screen());
  if (m_settingsWidget != nullptr)
    return;

  m_settingsWidget = new SettingsWidget(
      this, screenNumber, m_webEngine->page()->profile()->cachePath(),
      m_webEngine->page()->profile()->persistentStoragePath());
  m_settingsWidget->setWindowTitle(QApplication::applicationDisplayName() +
                                   " | Settings");
  m_settingsWidget->setWindowFlags(Qt::Dialog);

  connect(m_settingsWidget, &SettingsWidget::initLock, this,
          &MainWindow::initLock);
  connect(m_settingsWidget, &SettingsWidget::changeLockPassword, this,
          &MainWindow::changeLockPassword);
  connect(m_settingsWidget, &SettingsWidget::appAutoLockChanged, this,
          &MainWindow::appAutoLockChanged);
  connect(m_settingsWidget, &SettingsWidget::updateWindowTheme, this,
          &MainWindow::updateWindowTheme);
  connect(m_settingsWidget, &SettingsWidget::updatePageTheme, this,
          &MainWindow::updatePageTheme);
  connect(m_settingsWidget, &SettingsWidget::muteToggled, this,
          &MainWindow::toggleMute);
  connect(m_settingsWidget, &SettingsWidget::localApiSettingsChanged, this,
          &MainWindow::startLocalApi);

  connect(m_settingsWidget, &SettingsWidget::userAgentChanged,
          m_settingsWidget, [=](QString userAgentStr) {
            if (m_webEngine->page()->profile()->httpUserAgent() !=
                userAgentStr) {
              SettingsManager::instance().settings().setValue("useragent",
                                                              userAgentStr);
              updateSettingsUserAgentWidget();
              askToReloadPage();
            }
          });

  connect(m_settingsWidget, &SettingsWidget::autoPlayMediaToggled,
          m_settingsWidget, [=](bool checked) {
            WebEngineProfileManager::instance().profile()->settings()
                ->setAttribute(
                    QWebEngineSettings::PlaybackRequiresUserGesture, checked);
          });

  connect(m_settingsWidget, &SettingsWidget::zoomChanged, m_settingsWidget,
          [=]() {
            if (windowState() == Qt::WindowNoState ||
                !(windowState() & Qt::WindowMaximized)) {
              double currentFactor = SettingsManager::instance()
                                         .settings()
                                         .value("zoomFactor", 1.0)
                                         .toDouble();
              m_webEngine->page()->setZoomFactor(currentFactor);
            }
          });

  connect(m_settingsWidget, &SettingsWidget::zoomMaximizedChanged,
          m_settingsWidget, [=]() {
            if (windowState() & Qt::WindowMaximized ||
                windowState() & Qt::WindowFullScreen) {
              double currentFactor =
                  SettingsManager::instance()
                      .settings()
                      .value("zoomFactorMaximized", defaultZoomFactorMaximized)
                      .toDouble();
              m_webEngine->page()->setZoomFactor(currentFactor);
            }
          });

  connect(m_settingsWidget, &SettingsWidget::notificationPopupTimeOutChanged,
          m_settingsWidget, [=]() {
            setNotificationPresenter(m_webEngine->page()->profile());
          });

  connect(m_settingsWidget, &SettingsWidget::restartRequested, this,
          &MainWindow::restartApp);

  // Coming back from a restart: put the settings page back the way it was left,
  // then forget it, so an ordinary launch does not open it.
  {
    QSettings &s = SettingsManager::instance().settings();
    if (s.value(QStringLiteral("ui/settingsWasOpen"), false).toBool()) {
      s.setValue(QStringLiteral("ui/settingsWasOpen"), false);
      QTimer::singleShot(0, this, [this]() {
        showSettings();
        if (m_settingsWidget)
          m_settingsWidget->restoreUiState();
      });
    }
  }

  connect(m_settingsWidget, &SettingsWidget::webTweaksChanged, m_settingsWidget,
          [=]() {
            // Update the profile scripts for future page loads, and apply the
            // change to the already-loaded pages (Qt does not propagate profile
            // script changes to an existing page). Every account, not just the
            // current one: these buttons are drawn inside each account's page,
            // and in grid view they are all on screen at once.
            WebEngineProfileManager::instance().applyUserSettings();
            for (const Account &account : m_accounts)
              if (pageOf(account))
                pageOf(account)->runJavaScript(WebTweaks::scriptSource());
          });

  connect(m_settingsWidget, &SettingsWidget::followSystemThemeChanged,
          m_settingsWidget, [=]() { applySystemThemeIfEnabled(); });

  connect(m_settingsWidget, &SettingsWidget::trayIconChanged, this, [this]() {
    const bool hidden = SettingsManager::instance()
                            .settings()
                            .value("hideTrayIcon", false)
                            .toBool();
    m_systemTrayIcon->setVisible(!hidden);
    if (!hidden)
      updateTrayUnread();
  });

  connect(m_settingsWidget, &SettingsWidget::customCssChanged, m_settingsWidget,
          [=]() {
            CustomCss::install(WebEngineProfileManager::instance().profile());
            for (const Account &account : m_accounts)
              if (pageOf(account))
                pageOf(account)->runJavaScript(CustomCss::scriptSource());
          });

  connect(m_settingsWidget, &SettingsWidget::focusModeChanged, m_settingsWidget,
          [=]() {
            FocusMode::install(WebEngineProfileManager::instance().profile());
            for (const Account &account : m_accounts)
              if (pageOf(account))
                pageOf(account)->runJavaScript(FocusMode::scriptSource());
          });

  connect(m_settingsWidget, &SettingsWidget::hdMediaChanged, m_settingsWidget,
          [=]() {
            HdMedia::install(WebEngineProfileManager::instance().profile());
            for (const Account &account : m_accounts)
              if (pageOf(account))
                pageOf(account)->runJavaScript(HdMedia::scriptSource());
          });

  connect(m_settingsWidget, &SettingsWidget::transcriptionChanged, this, [this] {
    for (const Account &account : std::as_const(m_accounts))
      if (auto *page = qobject_cast<WebEnginePage *>(pageOf(account)))
        page->applyVoiceNotes();
  });
  connect(m_settingsWidget, &SettingsWidget::undoSendChanged, m_settingsWidget,
          [=]() {
            UndoSend::install(WebEngineProfileManager::instance().profile());
            // The live script self-retunes from its own state when re-run, so
            // enabling/disabling or changing the delay takes effect without a
            // reload.
            for (const Account &account : m_accounts)
              if (pageOf(account))
                pageOf(account)->runJavaScript(UndoSend::scriptSource());
          });

  connect(m_settingsWidget, &SettingsWidget::customJsChanged, m_settingsWidget,
          [=]() {
            // Reinstall for future loads; a full effect for script addons needs
            // a reload, so this only refreshes the injected collection.
            CustomJs::install(WebEngineProfileManager::instance().profile());
          });

  connect(m_settingsWidget, &SettingsWidget::diagnosticsChanged,
          m_settingsWidget, [=]() {
            // Install (or remove) for future loads, and run it on every open
            // page so turning it on starts collecting without a reload.
            Diagnostics::install(WebEngineProfileManager::instance().profile());
            const bool on = Diagnostics::scrollProbeEnabled();
            for (const Account &account : m_accounts) {
              if (!pageOf(account))
                continue;
              if (on)
                pageOf(account)->runJavaScript(Diagnostics::scrollProbeScript());
              pageOf(account)->runJavaScript(on ? TypingProbe::script()
                                                : TypingProbe::stopScript());
            }
            if (!on)
              TypingProbe::remember(QString());
          });

  connect(m_settingsWidget, &SettingsWidget::copyDiagnosticsRequested,
          m_settingsWidget, [=]() {
            QWebEnginePage *page = m_webEngine ? m_webEngine->page() : nullptr;
            if (!page)
              return;
            page->runJavaScript(
                Diagnostics::readbackScript(), [this](const QVariant &v) {
                  const QString data = v.toString().trimmed();
                  if (data.isEmpty()) {
                    QMessageBox::information(
                        m_settingsWidget, tr("Diagnostics"),
                        tr("Nothing has been measured yet. Turn on collection, "
                           "scroll a chat or type for a few seconds, then "
                           "copy."));
                    return;
                  }
                  QGuiApplication::clipboard()->setText(data);
                  DebugLog::append(QStringLiteral("diagnostics: ") + data);
                  QMessageBox::information(
                      m_settingsWidget, tr("Diagnostics"),
                      tr("The figures were copied to the clipboard (and added "
                         "to the log). Paste them into your bug report."));
                });
          });

  connect(m_settingsWidget, &SettingsWidget::chatWallpaperChanged,
          m_settingsWidget, [=]() {
            ChatWallpaper::install(WebEngineProfileManager::instance().profile());
            if (m_webEngine && m_webEngine->page())
              m_webEngine->page()->runJavaScript(ChatWallpaper::scriptSource());
          });

  connect(m_settingsWidget, &SettingsWidget::chatThemeChanged, m_settingsWidget,
          [=]() {
            ChatTheme::install(WebEngineProfileManager::instance().profile());
            if (!m_webEngine || !m_webEngine->page())
              return;
            const QString js = ChatTheme::scriptSource();
            // "none" injects nothing, so the live page needs to be told to drop
            // the stylesheet a previous theme left behind.
            m_webEngine->page()->runJavaScript(
                js.isEmpty()
                    ? QStringLiteral("(function(){var e=document.getElementById("
                                     "'whatly-chat-theme'); if (e) e.remove();"
                                     "window.__whatlyChatThemeApply = null;})();")
                    : js);
          });

  connect(m_settingsWidget, &SettingsWidget::privacyBlurChanged,
          m_settingsWidget, [=]() {
            WebEngineProfileManager::instance().applyUserSettings();
            for (const Account &account : m_accounts)
              if (pageOf(account))
                pageOf(account)->runJavaScript(
                    PrivacyBlur::scriptSource());
          });

  connect(m_settingsWidget, &SettingsWidget::chatListStripChanged,
          m_settingsWidget, [=]() {
            WebEngineProfileManager::instance().applyUserSettings();
            for (const Account &account : m_accounts)
              if (pageOf(account))
                pageOf(account)->runJavaScript(
                    ChatListStrip::scriptSource());
          });

  connect(m_settingsWidget, &SettingsWidget::fontChanged, m_settingsWidget,
          [=]() {
            WebFont::install(WebEngineProfileManager::instance().profile());
            for (const Account &account : m_accounts)
              if (pageOf(account))
                pageOf(account)->runJavaScript(WebFont::scriptSource());
          });

  connect(m_settingsWidget, &SettingsWidget::mutedStatusChanged,
          m_settingsWidget, [=]() {
            MutedStatus::install(WebEngineProfileManager::instance().profile());
            for (const Account &account : m_accounts)
              if (pageOf(account))
                pageOf(account)->runJavaScript(MutedStatus::scriptSource());
          });

  connect(m_settingsWidget, &SettingsWidget::spellCheckChanged, m_settingsWidget,
          [=]() { WebEngineProfileManager::instance().applyUserSettings(); });

  connect(m_settingsWidget, &SettingsWidget::notify, m_settingsWidget,
          [=](QString message) { showNotification("", message); });

  connect(m_settingsWidget, &SettingsWidget::linkedDeviceNameChanged,
          m_settingsWidget, [=]() {
            // Re-apply to every account's profile for future loads, and to each
            // live page (Qt does not propagate profile script changes to an
            // existing page). Each account keeps its own label.
            WebEngineProfileManager::instance().applyUserSettings();
            for (const Account &account : m_accounts) {
              if (pageOf(account))
                pageOf(account)->runJavaScript(
                    LinkedDeviceName::scriptSource(account.name.isEmpty() ||
                                                           account.id.isEmpty()
                                                       ? QString()
                                                       : account.name));
            }
          });

  m_settingsWidget->appLockSetChecked(SettingsManager::instance()
                                          .settings()
                                          .value("lockscreen", false)
                                          .toBool());
}

void MainWindow::showSettings(bool isAskedByCLI) {
  if (m_lockWidget && m_lockWidget->getIsLocked()) {
    show();
    // Present the unlock screen rather than only nagging: the bug report was
    // being told to unlock with no unlock window anywhere on screen.
    ensureLockVisible();
    if (isAskedByCLI)
      showNotification(QApplication::applicationDisplayName() + tr("| Error"),
                       tr("Unlock to access Settings."));
    return;
  }
  if (m_webEngine == nullptr) {
    QMessageBox::critical(
        this, QApplication::applicationDisplayName() + tr("| Error"),
        tr("Unable to initialize settings module.\nWebengine is not initialized."));
    return;
  }
  if (!m_settingsWidget->isVisible()) {
    updateSettingsUserAgentWidget();
    m_settingsWidget->refresh();
    QRect screenRect = screen()->geometry();
    if (!screenRect.contains(m_settingsWidget->pos()))
      m_settingsWidget->move(screenRect.center() -
                             m_settingsWidget->rect().center());
    m_settingsWidget->show();
  }
}

void MainWindow::updateSettingsUserAgentWidget() {
  m_settingsWidget->updateDefaultUAButton(
      m_webEngine->page()->profile()->httpUserAgent());
}

void MainWindow::askToReloadPage() {
  QMessageBox msgBox;
  msgBox.setWindowTitle(QApplication::applicationDisplayName() + tr(" | Action required"));
  msgBox.setInformativeText(tr("Page needs to be reloaded to continue."));
  msgBox.setStandardButtons(QMessageBox::Ok);
  msgBox.exec();
  doAppReload();
}

// ── Lifecycle events ──────────────────────────────────────────────────────────

void MainWindow::closeEvent(QCloseEvent *event) {
  saveWindowGeometry();
  SettingsManager::instance().settings().sync();
  getPageTheme();
  QTimer::singleShot(500, m_settingsWidget,
                     [=]() { m_settingsWidget->refresh(); });

  // Hiding to the tray is only safe while the tray icon is actually there to
  // bring the window back; with it hidden, honour the close as a real quit.
  if (!m_isQuitting && QSystemTrayIcon::isSystemTrayAvailable() &&
      m_systemTrayIcon && m_systemTrayIcon->isVisible() &&
      SettingsManager::instance()
              .settings()
              .value("closeButtonActionCombo", 0)
              .toInt() == 0) {
    lockOnHideIfEnabled();
    hide();
    event->ignore();
    return;
  }
  event->accept();
  quitApp();
  QMainWindow::closeEvent(event);
}

void MainWindow::quitApp() {
  // Flush the final arrangement while the windows still exist and BEFORE
  // m_isQuitting blocks further saves — otherwise the collapse loop and the
  // teardown of the emptied detached windows would overwrite the layout with a
  // single-window state. Also clear the crash guard for this clean shutdown.
  saveWindowLayout();
  SettingsManager::instance().settings().setValue(
      QStringLiteral("windowLayout/restoreInProgress"), false);
  m_isQuitting = true;
  // Reparent any torn-off account views back into the main stack, so every view
  // is owned by the main window again and torn down in a known order at exit.
  // Collect the (possibly shared) detached windows so each is hidden and
  // scheduled for deletion exactly once — otherwise the now-empty top-levels
  // linger on screen during the async getPageTheme() shutdown delay and leak.
  QSet<DetachedAccountWindow *> detachedWindows;
  for (int i = 0; i < m_accounts.size(); ++i)
    if (m_accounts[i].window) {
      if (m_accounts[i].view)
        m_accountStack->addWidget(m_accounts[i].view);
      detachedWindows.insert(m_accounts[i].window);
      m_accounts[i].window = nullptr;
    }
  for (DetachedAccountWindow *win : detachedWindows)
    if (win) {
      win->hide();
      win->deleteLater();
    }
  saveWindowGeometry();
  SettingsManager::instance().settings().sync();
  getPageTheme();
  // Give the async getPageTheme() call above time to land before quitting.
  QTimer::singleShot(500, this, [=]() { qApp->quit(); });
}

void MainWindow::runMinimized() { m_minimizeAction->trigger(); }

void MainWindow::alreadyRunning() {
  setWindowState((windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
  show();
}

// ── Dialogs ───────────────────────────────────────────────────────────────────

void MainWindow::showAbout() {
  // For the bug report, if the diagnostics are on.
  if (Diagnostics::scrollProbeEnabled() && m_webEngine && m_webEngine->page())
    m_webEngine->page()->runJavaScript(
        TypingProbe::readbackScript(),
        [](const QVariant &v) { TypingProbe::remember(v.toString()); });
  About *about = new About(this);
  about->setWindowFlag(Qt::Dialog);
  about->setMinimumSize(about->sizeHint());
  about->adjustSize();
  about->setAttribute(Qt::WA_DeleteOnClose, true);
  about->show();
}

void MainWindow::showScheduledMessages() {
  auto *dialog = new ScheduledMessagesDialog(m_scheduledMessages, this);
  dialog->setWindowFlag(Qt::Dialog);
  dialog->setAttribute(Qt::WA_DeleteOnClose, true);
  dialog->show();
}

// The button in WhatsApp's rail is a switch, but the setting has five values.
// Flipping it off remembers which one was on, so flipping it back on restores
// what the user actually chose rather than resetting them to a default.
void MainWindow::togglePrivacyBlur() {
  QSettings &settings = SettingsManager::instance().settings();
  const QString current = PrivacyBlur::currentLevelId();

  if (current == QLatin1String("off")) {
    QString previous = settings.value(QStringLiteral("privacyBlurLast"))
                           .toString();
    if (previous.isEmpty() || previous == QLatin1String("off"))
      previous = QStringLiteral("both");
    PrivacyBlur::setCurrentLevelId(previous);
  } else {
    settings.setValue(QStringLiteral("privacyBlurLast"), current);
    PrivacyBlur::setCurrentLevelId(QStringLiteral("off"));
  }

  // Every account, not just the current one: the setting is app-wide, and in
  // grid view they are all on screen at once. See toggleChatListStrip().
  WebEngineProfileManager::instance().applyUserSettings();
  for (const Account &account : m_accounts)
    if (pageOf(account))
      pageOf(account)->runJavaScript(PrivacyBlur::scriptSource());
  if (m_settingsWidget)
    m_settingsWidget->refresh();   // keep the combo box telling the truth
}

// The command palette shows an action by its text, so the entry has to say what
// pressing it will DO, not what the feature is called.
void MainWindow::refreshChatListStripAction() {
  if (m_chatListStripAction)
    m_chatListStripAction->setText(ChatListStrip::isCollapsed()
                                       ? tr("Expand the chat list")
                                       : tr("Collapse the chat list"));
}

// Collapse WhatsApp's chat list to a strip of avatars, or bring it back.
// Reached from the button in WhatsApp's own rail and from the command palette.
void MainWindow::toggleChatListStrip() {
  ChatListStrip::setCollapsed(!ChatListStrip::isCollapsed());
  // Every account, not just the current one. The state is app-wide, but the
  // button that flips it sits inside a page — and in grid view every account is
  // on screen at once, so reaching only m_webEngine left the click apparently
  // doing nothing in the tile it was made in while a different tile collapsed.
  // applyUserSettings() reinstalls in every account's PROFILE for future loads;
  // the pages already open have to be told separately, as Qt does not propagate
  // a profile's script changes to them.
  WebEngineProfileManager::instance().applyUserSettings();
  for (const Account &account : m_accounts)
    if (pageOf(account))
      pageOf(account)->runJavaScript(ChatListStrip::scriptSource());
  refreshChatListStripAction();
}

void MainWindow::focusChatSearch() {
  // The account in the window being typed into, not the app-wide "active" one:
  // with a detached window in front, those are different accounts, and searching
  // the wrong one is worse than doing nothing.
  const int idx = focusedAccountIndex();
  if (idx < 0)
    return;
  // Which search to open is the page's decision, not ours: with a conversation
  // open the answer is the search within it, and only with none open is it the
  // chat list's box — which the script also has to expand the list for when it is
  // collapsed. All three of those are questions only the DOM can answer.
  //
  // Safe to ask the view for its page here, unlike a loop over every account:
  // this account is the one on screen, so its page already exists.
  if (m_accounts[idx].view && m_accounts[idx].view->page())
    m_accounts[idx].view->page()->runJavaScript(ChatNav::focusSearchScript());
}

// ── Rate widget ───────────────────────────────────────────────────────────────

void MainWindow::initRateWidget() {
  RateApp *rateApp = new RateApp(this, "snap://whatly", 5, 5, 1000 * 30);
  rateApp->setWindowTitle(QApplication::applicationDisplayName() + " | " +
                          tr("Rate Application"));
  rateApp->setVisible(false);
  rateApp->setWindowFlags(Qt::Dialog);
  rateApp->setAttribute(Qt::WA_DeleteOnClose, true);
  QPoint centerPos = geometry().center() - rateApp->geometry().center();
  connect(rateApp, &RateApp::showRateDialog, rateApp, [=]() {
    if (windowState() != Qt::WindowMinimized && isVisible() &&
        isActiveWindow()) {
      rateApp->move(centerPos);
      rateApp->show();
    } else {
      rateApp->delayShowEvent();
    }
  });
}
