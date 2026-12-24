// WebEngine page/profile lifecycle, reload, download, and page-theme handling.
#include "utils.h"
#include "portable.h"
#include "waselectors.h"
#include "mainwindow.h"

#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QFile>
#include <QRandomGenerator>
#include <QSystemTrayIcon>

#include "accounttabbar.h"
#include "cannedresponses.h"
#include "chatnav.h" // a chat picked from the tray, opened once its page is up
#include "common.h"
#include "scheduledmessages.h"
#include "webengineprofilemanager.h"
#include "webview.h"
#include "performance.h"
#include "translator.h"
#include <QPushButton>
#include <QJsonDocument>
#include <QDir>
#include <QFileDialog>
#include <QStandardPaths>
#include <QStorageInfo>

#include "storageinfo.h"
#include <QTimer>

// ── WebEngine view & page ─────────────────────────────────────────────────────
void MainWindow::createWebEngine() {
  WebEngineProfileManager::instance().applyUserSettings();

  // The central widget is now a tab bar over a stack of account views, rather
  // than a single view. With only the default account the tab bar hides itself,
  // so this is invisible until a second account is added.
  buildAccountArea();
  loadAccounts();
  // Optionally rebuild the multi-window arrangement (opt-in setting) before the
  // tabs/grid view mode is applied.
  restoreWindowLayout();

  // Restore the saved layout (tabs or grid) now that the accounts exist.
  setViewMode(static_cast<ViewMode>(
      SettingsManager::instance()
          .settings()
          .value("viewMode", static_cast<int>(ViewMode::Tabs))
          .toInt()));

  // Connection watchdog: poll the injected WebSocket health probe and reload
  // the page when WhatsApp's socket has died or gone silent.
  if (!m_connectionWatchdog) {
    m_connectionWatchdog = new QTimer(this);
    m_connectionWatchdog->setInterval(20000);
    connect(m_connectionWatchdog, &QTimer::timeout, this,
            &MainWindow::checkConnectionHealth);
    m_connectionWatchdog->start();
  }
}

// The single-account entry point, kept for the reload paths. It reloads the
// active account.
void MainWindow::createWebPage(bool offTheRecord) {
  Q_UNUSED(offTheRecord);
  if (m_activeAccount >= 0 && m_activeAccount < m_accounts.size())
    createPageFor(m_accounts[m_activeAccount].view,
                  m_accounts[m_activeAccount].id);
}

void MainWindow::createPageFor(WebView *view, const QString &accountId) {
  QWebEngineProfile *profile =
      WebEngineProfileManager::instance().profileFor(accountId);
  WebEngineProfileManager::instance().applyUserSettings();

  setNotificationPresenter(profile, accountId);

  auto *page = new WebEnginePage(profile, view);
  connect(page, &WebEnginePage::videoReady, this, &Utils::desktopOpenUrl);
  installPageBridge(page);
  const QString globalTheme = SettingsManager::instance()
                                  .settings()
                                  .value("windowTheme", "light")
                                  .toString();
  const bool dark =
      AccountIdentity::effectiveTheme(accountId, globalTheme) == "dark";
  const QColor pageBg = dark ? QColor(17, 27, 33)      // WhatsApp dark bg
                             : QColor(240, 240, 240);  // WhatsApp light bg
  page->setBackgroundColor(pageBg);
  // Paint the view widget itself in the same colour, so the area exposed while
  // Chromium is still repainting a live resize shows the page colour rather than
  // a flash of the default (or a mismatched theme) background.
  view->setStyleSheet(
      QStringLiteral("QWebEngineView{background:%1;}").arg(pageBg.name()));
  view->setPage(page);

  auto randomValue = QRandomGenerator::global()->generateDouble() * 300.0;
  page->setUrl(
      QUrl("https://web.whatsapp.com?v=" + QString::number(randomValue)));

  connect(profile, &QWebEngineProfile::downloadRequested,
          &m_downloadManagerWidget, &DownloadManagerWidget::downloadRequested);
  connect(page, &QWebEnginePage::fullScreenRequested, this,
          &MainWindow::fullScreenRequested);

  double currentFactor = SettingsManager::instance()
                             .settings()
                             .value("zoomFactor", 1.0)
                             .toDouble();
  page->setZoomFactor(currentFactor);

  // The account now has a page, so everything that walks the account list may
  // reach it. Recorded here rather than at each call site, because this is the
  // only place a page is ever built.
  const int idx = accountIndexForView(view);
  if (idx >= 0) {
    m_accounts[idx].loaded = true;
    m_accounts[idx].ready = false; // a page, but nothing on it yet
  }
}

// Buttons Whatly injects into WhatsApp's own UI need a way back into the app.
// QWebChannel is that way: it exposes exactly one object, with exactly the slots
// PageBridge declares — the page can reach nothing else.
void MainWindow::installPageBridge(QWebEnginePage *page) {
  if (!m_pageBridge) {
    m_pageBridge = new PageBridge(this);
    connect(m_pageBridge, &PageBridge::themeToggleRequested, this,
            &MainWindow::toggleTheme);
    connect(m_pageBridge, &PageBridge::privacyBlurToggleRequested, this,
            &MainWindow::togglePrivacyBlur);
    connect(m_pageBridge, &PageBridge::chatListStripToggleRequested, this,
            &MainWindow::toggleChatListStrip);
    connect(m_pageBridge, &PageBridge::zoomInRequested, this,
            &MainWindow::zoomIn);
    connect(m_pageBridge, &PageBridge::zoomOutRequested, this,
            &MainWindow::zoomOut);
    connect(m_pageBridge, &PageBridge::zoomResetRequested, this,
            &MainWindow::zoomReset);
    connect(m_pageBridge, &PageBridge::scheduledMessageFinished, this,
            [this](const QString &id, bool ok, const QString &error) {
              if (!m_proposalId.isEmpty() && id == m_proposalId) {
                if (ok)
                  return finishProposal(200, QStringLiteral("status"),
                                        QStringLiteral("sent"));
                return finishProposal(
                    502, QStringLiteral("error"),
                    error == QLatin1String("draft")
                        ? QStringLiteral("Accepted, but not sent: that chat has "
                                         "an unsent draft.")
                        : QStringLiteral("Accepted, but not sent: no chat with "
                                         "exactly that name was found."));
              }
              if (m_scheduledMessages)
                m_scheduledMessages->reportResult(id, ok, error);
            });
    connect(m_pageBridge, &PageBridge::incomingMessageReceived, this,
            &MainWindow::handleIncomingMessage);
    connect(m_pageBridge, &PageBridge::messageEvent, this,
            [this](const QString &json) {
              // The app lock hides the chats from other programs too.
              const bool locked = m_lockWidget && m_lockWidget->getIsLocked();
              const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
              if (m_localApi && !locked && doc.isObject())
                m_localApi->publishMessage(doc.object());
            });
    connect(m_pageBridge, &PageBridge::settingsRequested, this,
            [this]() { showSettings(); });
  }
  if (!m_webChannel) {
    m_webChannel = new QWebChannel(this);
    m_webChannel->registerObject(QStringLiteral("whatlyBridge"), m_pageBridge);
  }
  page->setWebChannel(m_webChannel);

  // Qt puts the transport in place, but the page still has to speak the
  // protocol: qwebchannel.js ships inside the QtWebChannel library as a
  // resource, and is injected here rather than vendored into the tree.
  QFile js(QStringLiteral(":/qtwebchannel/qwebchannel.js"));
  if (!js.open(QIODevice::ReadOnly)) {
    qWarning() << "qwebchannel.js is missing; injected page buttons will do "
                  "nothing";
    return;
  }

  QWebEngineScript bridge;
  bridge.setName(QStringLiteral("whatly-page-bridge"));
  bridge.setSourceCode(QString::fromUtf8(js.readAll()) + QStringLiteral(R"js(
    (function connect() {
      if (typeof qt === 'undefined' || !qt.webChannelTransport) {
        setTimeout(connect, 50);   // the transport lands slightly after us
        return;
      }
      new QWebChannel(qt.webChannelTransport, function (channel) {
        window.__whatlyBridge = channel.objects.whatlyBridge;
      });
    })();
  )js"));
  bridge.setInjectionPoint(QWebEngineScript::DocumentCreation);
  bridge.setWorldId(QWebEngineScript::MainWorld);
  bridge.setRunsOnSubFrames(false);

  QWebEngineScriptCollection &scripts = page->scripts();
  const auto stale = scripts.find(bridge.name());
  for (const auto &script : stale)
    scripts.remove(script);
  scripts.insert(bridge);

  // With no system tray there is no tray menu, and the window has no menu bar or
  // chrome of its own, so Settings can only be reached by the (undiscoverable)
  // Ctrl+P — which is what issue #103 ran into. Give exactly those users a small
  // floating gear that opens Settings through the bridge. Not injected when a
  // tray is present, so the usual chrome-less look is unchanged.
  {
    QWebEngineScript gear;
    gear.setName(QStringLiteral("whatly-settings-affordance"));
    const auto staleGear = scripts.find(gear.name());
    for (const auto &script : staleGear)
      scripts.remove(script);
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
      gear.setSourceCode(settingsAffordanceScript());
      gear.setInjectionPoint(QWebEngineScript::DocumentReady);
      gear.setWorldId(QWebEngineScript::MainWorld);
      gear.setRunsOnSubFrames(false);
      scripts.insert(gear);
    }
  }

  // The scheduled-message sender rides along on every load: it looks for a job
  // left in sessionStorage (which survives the navigation the send triggers)
  // and clicks Send once the chat is open, reporting back over the bridge.
  QWebEngineScript sender;
  sender.setName(QStringLiteral("whatly-scheduled-sender"));
  sender.setSourceCode(ScheduledMessages::senderScriptSource());
  sender.setInjectionPoint(QWebEngineScript::DocumentReady);
  sender.setWorldId(QWebEngineScript::MainWorld);
  sender.setRunsOnSubFrames(false);
  const auto staleSender = scripts.find(sender.name());
  for (const auto &script : staleSender)
    scripts.remove(script);
  scripts.insert(sender);

  // The attachment sender: like the scheduled sender, it looks for a job left
  // in sessionStorage (which survives the navigation that opens the chat),
  // feeds the file into WhatsApp Web's attach input, sets the caption and
  // clicks Send. Best-effort and defensive — if WhatsApp Web's DOM changes it
  // silently stops rather than breaking the page.
  QWebEngineScript attach;
  attach.setName(QStringLiteral("whatly-attachment-sender"));
  attach.setSourceCode(attachmentSenderScriptSource());
  attach.setInjectionPoint(QWebEngineScript::DocumentReady);
  attach.setWorldId(QWebEngineScript::MainWorld);
  attach.setRunsOnSubFrames(false);
  const auto staleAttach = scripts.find(attach.name());
  for (const auto &script : staleAttach)
    scripts.remove(script);
  scripts.insert(attach);

  // The auto-reply observer: watches the open conversation for new *incoming*
  // messages and reports each one over the bridge, so MainWindow can evaluate
  // the auto-reply rules and send a reply. Defensive — narrow observer, no-op
  // when nothing matches.
  QWebEngineScript observer;
  observer.setName(QStringLiteral("whatly-autoreply-observer"));
  observer.setSourceCode(autoReplyObserverScriptSource());
  observer.setInjectionPoint(QWebEngineScript::DocumentReady);
  observer.setWorldId(QWebEngineScript::MainWorld);
  observer.setRunsOnSubFrames(false);
  const auto staleObs = scripts.find(observer.name());
  for (const auto &script : staleObs)
    scripts.remove(script);
  scripts.insert(observer);

  // The name/group sender: for `--send` to a contact or group given by name
  // (or a group id), it opens the target chat from a job left in
  // sessionStorage — typing the name into WhatsApp Web's chat search and
  // clicking the result whose title matches EXACTLY (case-insensitive), so a
  // message never lands in the wrong chat — then types the text and sends.
  // A group id is opened best-effort through WhatsApp Web's internal store,
  // which is not always reachable. Defensive: if nothing matches it aborts
  // rather than guessing.
  QWebEngineScript nameSender;
  nameSender.setName(QStringLiteral("whatly-name-sender"));
  nameSender.setSourceCode(nameSenderScriptSource());
  nameSender.setInjectionPoint(QWebEngineScript::DocumentReady);
  nameSender.setWorldId(QWebEngineScript::MainWorld);
  nameSender.setRunsOnSubFrames(false);
  const auto staleName = scripts.find(nameSender.name());
  for (const auto &script : staleName)
    scripts.remove(script);
  scripts.insert(nameSender);
}

// The page-side automation for `--send --file`. Injected on every load; a no-op
// until a job appears in sessionStorage under 'whatlyAttachJob'. Verified live
// against current WhatsApp Web: type the caption into the composer first, then
// A small floating gear that opens Settings through the bridge, injected only
// when there is no system tray (issue #103). Kept deliberately plain and out of
// the way (bottom-left, half-faded until hovered) since it exists as a fallback,
// not decoration. Its label is the already-translated "Settings".
QString MainWindow::settingsAffordanceScript() {
  QString label = tr("Settings");
  label.replace(QLatin1Char('\\'), QLatin1String("\\\\"))
      .replace(QLatin1Char('\''), QLatin1String("\\'"));
  return QStringLiteral(R"JS(
    (function(){
      if (window.__whatlySettingsFab) return;
      window.__whatlySettingsFab = true;
      function add(){
        if (!document.body || document.getElementById('whatly-settings-fab')) return;
        var b = document.createElement('button');
        b.id = 'whatly-settings-fab';
        b.type = 'button';
        b.title = ')JS") +
         label + QStringLiteral(R"JS(';
        b.setAttribute('aria-label', b.title);
        b.textContent = '⚙';
        b.style.cssText = 'position:fixed;left:10px;bottom:10px;z-index:2147483647;'
          + 'width:34px;height:34px;border-radius:50%;border:none;cursor:pointer;'
          + 'font-size:17px;line-height:34px;text-align:center;padding:0;'
          + 'background:rgba(0,0,0,.55);color:#fff;opacity:.5;'
          + 'transition:opacity .15s;box-shadow:0 1px 4px rgba(0,0,0,.4);';
        b.addEventListener('mouseenter', function(){ b.style.opacity='1'; });
        b.addEventListener('mouseleave', function(){ b.style.opacity='.5'; });
        b.addEventListener('click', function(){
          try { if (window.__whatlyBridge && window.__whatlyBridge.openSettings)
            window.__whatlyBridge.openSettings(); } catch (e) {}
        });
        document.body.appendChild(b);
      }
      if (document.body) add();
      else document.addEventListener('DOMContentLoaded', add);
    })();
  )JS");
}

// ── Reload & load events ──────────────────────────────────────────────────────

void MainWindow::doAppReload() {
  if (m_webEngine->page())
    m_webEngine->page()->disconnect();
  createWebPage(false);
}

void MainWindow::doReload(bool byPassCache, bool isAskedByCLI,
                          bool byLoadingQuirk) {
  if (byLoadingQuirk) {
    m_webEngine->triggerPageAction(QWebEnginePage::ReloadAndBypassCache,
                                   byPassCache);
    return;
  }

  if (m_lockWidget && !m_lockWidget->getIsLocked()) {
    this->showNotification(QApplication::applicationDisplayName(),
                           QObject::tr("Reloading..."));
  } else {
    ensureLockVisible();   // give the user the unlock screen, not just a refusal
    QString error = tr("Unlock to Reload the App.");
    if (isAskedByCLI) {
      this->showNotification(QApplication::applicationDisplayName() + tr("| Error"),
                             error);
    } else {
      QMessageBox::critical(this, QApplication::applicationDisplayName() + tr("| Error"),
                            error);
    }
    this->show();
    return;
  }
  m_webEngine->triggerPageAction(QWebEnginePage::ReloadAndBypassCache,
                                 byPassCache);
}

// WhatsApp changes its page without notice, and what Whatly does on it then
// stops working silently. Say so in the log and in the bug report.
void MainWindow::checkPageParts() {
  m_webEngine->page()->runJavaScript(
      WaSelectors::checkScript(), [this](const QVariant &result) {
        const QStringList missing = m_pageCheck.update(
            QJsonDocument::fromJson(result.toString().toUtf8()).object());
        if (!missing.isEmpty())
          qWarning().noquote()
              << "WhatsApp Web's page has changed; Whatly cannot find its"
              << missing.join(QStringLiteral(", "));
        WaSelectors::setLastSummary(m_pageCheck.summary());
      });
}

void MainWindow::checkConnectionHealth() {
  if (!m_webEngine || !m_webEngine->page())
    return;
  // Don't reload while the app is locked (would fight the lock screen).
  if (m_lockWidget && m_lockWidget->getIsLocked())
    return;
  // Cooldown: never auto-reload more than once per 60s, to avoid reload storms.
  if (m_lastWatchdogReload.isValid() && m_lastWatchdogReload.elapsed() < 60000)
    return;

  m_webEngine->page()->runJavaScript(
      QStringLiteral("(typeof window.__whatlyWsState==='function')?"
                     "window.__whatlyWsState():'idle'"),
      [this](const QVariant &result) {
        const QString state = result.toString();

        // Reflect the connection in the tray icon (see getTrayIcon). "ok" is
        // connected; "stuck" and "idle" (still connecting / offline) are not.
        const bool connected = state == QLatin1String("ok");
        if (connected != m_trayConnected) {
          m_trayConnected = connected;
          updateTrayUnread();   // repaint the tray icon in the new state
          // #208: spell the state out in the tray tooltip too, so a silent
          // disconnect after a suspend/resume is noticeable, not just a dimmer
          // icon.
          if (m_systemTrayIcon)
            m_systemTrayIcon->setToolTip(
                connected ? QApplication::applicationDisplayName()
                          : tr("Waiting for network…"));
        }

        if (state == QLatin1String("ok")) {
          // Connection healthy again: reset so a future, unrelated hang gets a
          // fresh set of recovery attempts.
          m_watchdogStrikes = 0;
          m_watchdogReloads = 0;
          m_watchdogGaveUp = false;
          if (m_offlineBanner && m_offlineBanner->isVisible())
            m_offlineBanner->hide();
          checkPageParts();
          return;
        }

        if (state != QLatin1String("stuck")) {
          // "idle": still connecting or offline — nothing a reload would fix.
          m_watchdogStrikes = 0;
          return;
        }

        // Require two consecutive "stuck" reports (~20-40s) before acting, so a
        // brief reconnect gap or a momentarily idle socket is not mistaken for
        // a hang.
        if (++m_watchdogStrikes < 2)
          return;
        m_watchdogStrikes = 0;
        if (m_offlineBanner && !m_offlineBanner->isVisible())
          m_offlineBanner->show();

        // Allow 3 quick reloads per hang episode. If the connection is still
        // stuck after them, the cause is usually not something a reload fixes
        // (no disk space, network down, ...), so slow down to one reload every
        // 10 minutes rather than stopping: a page whose reload stalled never
        // reports "ok" again by itself, so stopping would leave it dead until
        // the app is restarted. The counter resets once the connection reports
        // healthy again (state == "ok").
        if (m_watchdogReloads >= 3) {
          if (!m_watchdogGaveUp) {
            m_watchdogGaveUp = true;
            qWarning() << "Connection watchdog: still stuck after 3 reloads, "
                          "retrying every 10 minutes until it recovers.";
          }
          if (m_lastWatchdogReload.elapsed() < 600000)
            return;
        }

        ++m_watchdogReloads;
        m_lastWatchdogReload.restart();
        if (m_watchdogReloads <= 3)
          qWarning() << "Connection watchdog: WhatsApp WebSocket stuck, reload"
                     << m_watchdogReloads << "of 3.";
        else
          qWarning() << "Connection watchdog: WhatsApp WebSocket still stuck,"
                     << "slow reload" << m_watchdogReloads - 3;
        if (m_webEngine && m_webEngine->page()) {
          m_webEngine->page()->runJavaScript(
              QStringLiteral("(function(){var b=document.querySelector('footer "
                             "[contenteditable=\"true\"]');return b?b.innerText:'';})()"),
              [this](const QVariant &draft) {
                const QString d = draft.toString();
                if (!d.trimmed().isEmpty())
                  m_pendingDraftText = d;
                if (m_webEngine)
                  m_webEngine->triggerPageAction(
                      QWebEnginePage::ReloadAndBypassCache);
              });
        }
      });
}

void MainWindow::handleLoadFinished(bool loaded) {
  if (loaded) {
    qDebug() << "Loaded";
    // The page rendered: disarm the start-up crash watch and reset any safe-
    // rendering recovery level, so a one-off crash does not stick (issue #3).
    Performance::markStartupSucceeded();
    m_watchdogStrikes = 0; // fresh document, start clean
    if (m_offlineBanner && m_offlineBanner->isVisible())
      m_offlineBanner->hide();
    if (!m_pendingDraftText.isEmpty() && m_webEngine && m_webEngine->page()) {
      const QString draft = m_pendingDraftText;
      m_pendingDraftText.clear();
      QTimer::singleShot(1500, this, [this, draft]() {
        if (m_webEngine && m_webEngine->page())
          m_webEngine->page()->runJavaScript(CannedResponses::insertScript(draft));
      });
    }
    checkLoadedCorrectly();
    // The page that just loaded, which is not necessarily the one on screen —
    // see updatePageTheme(). Falling back to all of them keeps a load that
    // arrives without an identifiable sender behaving as it used to.
    if (const int idx = accountIndexForView(sender()); idx >= 0) {
      m_accounts[idx].ready = true;
      applyPageTheme(pageOf(m_accounts[idx]));
      if (LocalApi::isConfigured() && LocalApi::isEventsEnabled())
        applyMessageEvents(idx);
      // A chat picked from the tray while this account had no page: this is the
      // moment there is a chat list to find it in.
      if (!m_pendingChatName.isEmpty() &&
          m_pendingChatAccount == m_accounts[idx].id) {
        const QString chat = m_pendingChatName;
        m_pendingChatName.clear();
        if (QWebEnginePage *page = pageOf(m_accounts[idx]))
          page->runJavaScript(ChatNav::openChatByNameScript(chat));
      }
    } else {
      updatePageTheme();
    }
    handleZoom();
    if (m_settingsWidget != nullptr)
      m_settingsWidget->refresh();
    // WhatsApp Web is up: begin (or continue) the scheduled-message queue, so
    // anything that fell due while the app was closed goes out now. start() is
    // idempotent and only sends once the page has loaded.
    if (m_scheduledMessages != nullptr)
      m_scheduledMessages->start();
    // The page is up, so window.Debug.VERSION is now readable: cache the
    // WhatsApp Web version of whichever account just finished, for its tooltip.
    if (auto *loadedView = qobject_cast<WebView *>(sender()))
      captureAccountVersion(loadedView);
    else if (auto *active = qobject_cast<WebView *>(m_webEngine))
      captureAccountVersion(active);
    // Warn once if this build's Qt WebEngine cannot handle H.264/MP4 (the
    // official/aqt Qt used by the portable builds ships no proprietary codecs),
    // so a failed video attach is explained rather than mysterious (issue #34).
    checkMediaCodecs();
  }
}

void MainWindow::checkMediaCodecs() {
  if (m_codecCheckDone || !m_webEngine || !m_webEngine->page())
    return;
  m_codecCheckDone = true; // run the probe at most once per session
  auto &settings = SettingsManager::instance().settings();
  const bool codecNoticeShown =
      settings.value("mediaCodecNoticeShown", false).toBool();
  // WhatsApp greys out calls for a Chrome newer than it lists, and the default
  // user agent follows the installed Chromium, so Qt 6.11 already reports 140
  // where 130 still gets the call buttons (#97). Told once, like the codecs.
  const bool callsUaNoticeDue =
      !settings.value("callsUserAgentNoticeShown", false).toBool() &&
      chromeMajorVersion(m_webEngine->page()->profile()->httpUserAgent()) >
          kLastChromeWithCalls;
  if (codecNoticeShown && !callsUaNoticeDue)
    return; // nothing left to tell

  // Ask the engine whether it can play H.264 (what WhatsApp needs for MP4).
  m_webEngine->page()->runJavaScript(
      QStringLiteral(
          "(function(){try{var v=document.createElement('video');"
          "return v.canPlayType('video/mp4; codecs=\"avc1.42E01E\"')||'';}"
          "catch(e){return 'err';}})();"),
      [this, codecNoticeShown, callsUaNoticeDue](const QVariant &v) {
        const QString r = v.toString();
        if (r != QLatin1String("")) { // supported (or probe failed)
          // Only an engine that can make calls is worth pointing at the user
          // agent: without the codecs the notice below already says calls fail.
          if (!callsUaNoticeDue || !m_webEngine || !m_webEngine->page())
            return;
          SettingsManager::instance().settings().setValue(
              "callsUserAgentNoticeShown", true);
          const int reported = chromeMajorVersion(
              m_webEngine->page()->profile()->httpUserAgent());
          const QString text =
              tr("WhatsApp greys out voice and video calls for the Chrome "
                 "version this user agent reports (%1). To get them back, set "
                 "the user agent in Settings to one that reports Chrome %2. "
                 "(Click to dismiss.)")
                  .arg(reported)
                  .arg(kLastChromeWithCalls);
          m_webEngine->page()->runJavaScript(
              Translate::toastScript(text, /*persistent=*/true, /*top=*/true));
          return;
        }
        if (codecNoticeShown)
          return; // already told the user once
        SettingsManager::instance().settings().setValue("mediaCodecNoticeShown",
                                                        true);
        if (!m_webEngine || !m_webEngine->page())
          return;
        QString text =
#ifdef Q_OS_LINUX
            // On the Debian family the advice below names something nobody can
            // get: the app's floor is Qt 6.9, Ubuntu 24.04 — Mint 22.x's base —
            // offers 6.4.2, and no current Debian or Ubuntu release ships a Qt
            // WebEngine that is both new enough and codec-enabled. The Flatpak
            // builds against io.qt.qtwebengine.BaseApp and does have them, so
            // it is the one build a reader can act on today.
            tr("This build cannot send H.264/MP4 videos: its browser engine "
               "was built without the proprietary codecs. Photos and WebM/VP9 "
               "videos work. For MP4, use the Flatpak, whose engine is built "
               "with them. (Click to dismiss.)");
#else
            // Off Linux there is no Flatpak and no codec-enabled build of
            // Whatly at all: Qt's own binaries (used by the Windows and macOS
            // builds) ship without the proprietary codecs, so pointing at
            // "another package" would name something that does not exist
            // (issue #93). Say plainly what does not work and what does, and
            // offer a real way through instead of a package that was never
            // built.
            tr("This build cannot send H.264/MP4 videos: its browser engine "
               "was built without the proprietary codecs, and no build of "
               "Whatly with them exists for this platform. Photos and WebM/VP9 "
               "videos work; to send an MP4, convert it to WebM first or share "
               "it as a document. (Click to dismiss.)");
#endif
        // WhatsApp Web's voice/video calls need the same H.264 codec, so a
        // codec-free engine greys them out as "unsupported browser" (issue #97).
        // Same root cause, so it rides this same one-time notice rather than a
        // second popup. Appended as its own string, leaving the two MP4 messages
        // (and their translations) untouched.
        text += QLatin1Char(' ') +
                tr("Voice and video calls need the same codecs, so this build "
                   "cannot make them either.");
        m_webEngine->page()->runJavaScript(
            Translate::toastScript(text, /*persistent=*/true, /*top=*/true));
      });
}

void MainWindow::checkLoadedCorrectly() {
  if (!m_webEngine || !m_webEngine->page())
    return;

  m_webEngine->page()->runJavaScript(
      "document.querySelector('body').className",
      [this](const QVariant &result) {
        if (result.toString().contains("page-version", Qt::CaseInsensitive)) {
          qDebug() << "Test 1 found" << result.toString();
          m_webEngine->page()->runJavaScript(
              "document.getElementsByTagName('body')[0].innerText = ''");
          loadingQuirk("test1");
        } else if (m_webEngine->title().contains("Error",
                                                 Qt::CaseInsensitive)) {
          Utils::delete_cache(m_webEngine->page()->profile()->cachePath());
          Utils::delete_cache(
              m_webEngine->page()->profile()->persistentStoragePath());
          SettingsManager::instance().settings().setValue("useragent",
                                                          defaultUserAgentStr);
          Utils::DisplayExceptionErrorDialog(
              "test1 handleWebViewTitleChanged(title) title: Error, "
              "Resetting UA, Quiting!\nUA: " +
              SettingsManager::instance()
                  .settings()
                  .value("useragent", "DefaultUA")
                  .toString());
          m_quitAction->trigger();
        } else {
          qDebug() << "Test 1 loaded correctly, value:" << result.toString();
        }
      });
}

void MainWindow::loadingQuirk(const QString &test) {
  if (m_correctlyLoadedRetries > -1) {
    qWarning() << test << "checkLoadedCorrectly()/loadingQuirk()/doReload()"
               << m_correctlyLoadedRetries;
    doReload(false, false, true);
    m_correctlyLoadedRetries--;
  } else {
    Utils::delete_cache(m_webEngine->page()->profile()->cachePath());
    Utils::delete_cache(
        m_webEngine->page()->profile()->persistentStoragePath());
    SettingsManager::instance().settings().setValue("useragent",
                                                    defaultUserAgentStr);
    Utils::DisplayExceptionErrorDialog(
        test +
        " checkLoadedCorrectly()/loadingQuirk() reload retries 0, Resetting "
        "UA, Quiting!\nUA: " +
        SettingsManager::instance()
            .settings()
            .value("useragent", "DefaultUA")
            .toString());
    m_quitAction->trigger();
  }
}

// ── Misc web engine helpers ───────────────────────────────────────────────────

void MainWindow::toggleMute(const bool &checked) {
  // Mute every account, not just the visible one — a background account's call
  // tone or notification sound should go quiet too.
  for (const Account &account : m_accounts)
    if (pageOf(account))
      pageOf(account)->setAudioMuted(checked);

  SettingsManager::instance().settings().setValue("muteAudio", checked);
  // Keep the tray action and the Settings checkbox showing the same state,
  // wherever the toggle came from.
  if (m_muteAction && m_muteAction->isChecked() != checked)
    m_muteAction->setChecked(checked);
  if (m_settingsWidget)
    m_settingsWidget->muteAudioSetChecked(checked);
}

// ── Data-folder space (avoid the full-disk LevelDB corruption, #43) ─────────
QString MainWindow::currentDataDir() const {
  const QString override = SettingsManager::instance()
                               .settings()
                               .value(QStringLiteral("storage/dataDir"))
                               .toString();
  return override.isEmpty()
             ? Portable::location(
                   QStandardPaths::AppLocalDataLocation)
             : override;
}

void MainWindow::checkStorageSpace() {
  const QString dir = currentDataDir();
  QDir().mkpath(dir);
  const QStorageInfo vol(dir);
  if (!vol.isValid())
    return;
  const qint64 freeBytes = vol.bytesAvailable();
  // A truncated LevelDB write on a full volume corrupts WhatsApp Web's storage
  // and forces a re-link, so warn while there is still room to act. 1 GB.
  if (freeBytes < 0 || freeBytes >= 1024LL * 1024 * 1024)
    return;

  QMessageBox box(this);
  box.setIcon(QMessageBox::Warning);
  box.setWindowTitle(tr("Low disk space"));
  box.setText(tr("Whatly's data folder has only %1 free.")
                  .arg(StorageInfo::humanReadable(freeBytes)));
  box.setInformativeText(
      tr("With so little space, WhatsApp Web's local database can be corrupted "
         "by a truncated write, which forces you to link your phone again. Move "
         "Whatly's data folder to a disk with more room, or free up space."));
  QPushButton *change =
      box.addButton(tr("Change folder…"), QMessageBox::AcceptRole);
  box.addButton(tr("Later"), QMessageBox::RejectRole);
  box.exec();
  if (box.clickedButton() == change)
    promptChangeDataDir();
}

void MainWindow::promptChangeDataDir() {
  const QString dir = QFileDialog::getExistingDirectory(
      this, tr("Choose a data folder for Whatly"), QDir::homePath());
  if (dir.isEmpty())
    return;
  const QStorageInfo vol(dir);
  if (vol.isValid() && vol.bytesAvailable() >= 0 &&
      vol.bytesAvailable() < 1024LL * 1024 * 1024) {
    QMessageBox::warning(
        this, tr("Low disk space"),
        tr("That folder is also low on space (%1 free). Please pick another.")
            .arg(StorageInfo::humanReadable(vol.bytesAvailable())));
    return;
  }
  SettingsManager::instance().settings().setValue(
      QStringLiteral("storage/dataDir"), dir);
  const auto answer = QMessageBox::question(
      this, tr("Restart Whatly"),
      tr("Whatly will use \"%1\" as its data folder after a restart. Your "
         "current data stays where it is (you can move it there yourself). "
         "Restart now?")
          .arg(dir),
      QMessageBox::Yes | QMessageBox::No);
  if (answer == QMessageBox::Yes)
    restartApp();
}
