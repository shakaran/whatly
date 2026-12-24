// In-window accounts: a tab bar over a stack of WhatsApp views, one per signed-
// in account. The tab bar hides itself when only the default account exists, so
// a single-account setup is untouched by any of this.
#include "mainwindow.h"

#include "imageannotator.h"
#include "autoreply.h"
#include "notificationrules.h"
#include "storageinfo.h"

#include <QClipboard>
#include <QDebug>
#include <QEvent>
#include <QInputDialog>
#include <QApplication>
#include <QColorDialog>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QMenu>
#include <QStackedWidget>
#include <QPointer>
#include <QTabBar>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QScrollArea>
#include <QWidget>

#include "settingsmanager.h"
#include "customtitlebar.h"
#include "windowresizer.h"
#include "commandpalette.h"
#include "cannedresponses.h"

#include "accounttabbar.h"
#include "appprofile.h"
#include "common.h"
#include "detachedaccountwindow.h"
#include "utils.h"
#include "chatnav.h"
#include "performance.h"
#include "webview.h"
#include <QAction>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QWebEnginePage>

#include <QTimer>

void MainWindow::refreshAccountStrip() { refreshAccountTabs(); }

void MainWindow::buildAccountArea() {
  m_focusOrder.append(nullptr); // the main window starts as the focused ("main") one

  // Debounced layout save: window moves/resizes fire rapidly during a drag, so
  // coalesce them into a single write after the motion settles.
  m_layoutSaveTimer = new QTimer(this);
  m_layoutSaveTimer->setSingleShot(true);
  m_layoutSaveTimer->setInterval(500);
  connect(m_layoutSaveTimer, &QTimer::timeout, this,
          [this]() { saveWindowLayout(); });

  // Periodically freeze idle background accounts to save memory (opt-in). The
  // check is cheap and a no-op unless the setting is on.
  m_suspendTimer = new QTimer(this);
  m_suspendTimer->setInterval(60 * 1000);
  connect(m_suspendTimer, &QTimer::timeout, this,
          [this]() { suspendIdleAccounts(); });
  m_suspendTimer->start();

  // Unloading a window's accounts once it has been away for the configured delay
  // (issue #25). The interval is set each time a window goes, since it is that
  // delay and the user can change it; the sweep above is what catches the rest.
  m_offscreenTimer = new QTimer(this);
  m_offscreenTimer->setSingleShot(true);
  connect(m_offscreenTimer, &QTimer::timeout, this, [this]() {
    unloadOffscreenWindowAccounts();
    // One timer, and it has just been spent. Any window that is away but not yet
    // past its own wait would otherwise be left with nothing to come back for
    // until the next sweep, so the next deadline is armed here (issue #91).
    armOffscreenTimer();
  });

  // A title change is not the only way an unread count moves: marking a chat
  // read or unread by hand moves it without one, and so does reading a chat on
  // the phone. The page throttles the work — a call between reads simply hands
  // back the last number — so this costs a function call and a string per
  // account every few seconds.
  m_unreadTimer = new QTimer(this);
  m_unreadTimer->setInterval(3 * 1000);
  connect(m_unreadTimer, &QTimer::timeout, this,
          [this]() { countUnreadEverywhere(); });
  m_unreadTimer->start();
  auto *central = new QWidget(this);
  auto *layout = new QVBoxLayout(central);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  // Optional client-side title bar (frameless mode). Sits above everything —
  // unless the tabs are to share its row, in which case it is built further
  // down, beside them.
  const bool tabsInTitleBar = CustomTitleBar::tabsInTitleBar();
  if (CustomTitleBar::isEnabled() && !tabsInTitleBar)
    layout->addWidget(new CustomTitleBar(this, central));

  m_accountBar = new AccountTabBar(central);
  m_accountBar->setObjectName("accountBar");
  m_accountBar->setExpanding(false);
  m_accountBar->setDrawBase(false);
  m_accountBar->setFocusPolicy(Qt::NoFocus);
  m_accountBar->setContextMenuPolicy(Qt::CustomContextMenu);

  m_accountStack = new QStackedWidget(central);

  QSizePolicy expanding(QSizePolicy::Expanding, QSizePolicy::Expanding);
  expanding.setHorizontalStretch(1);
  expanding.setVerticalStretch(1);
  m_accountStack->setSizePolicy(expanding);

  // The grid container holds every account view at once when the grid mode is
  // active. The display stack flips between the tabbed stack (page 0) and the
  // grid (page 1); the account views are re-parented between the two on switch.
  m_gridContainer = new QWidget;
  auto *gbox = new QVBoxLayout(m_gridContainer);
  gbox->setContentsMargins(0, 0, 0, 0);
  gbox->setSpacing(0); // relayoutGrid fills this with the row/column splitters
  // A scroll area guarantees no tile is ever clipped/hidden: when the window is
  // too small to show every account at its usable minimum, thin scrollbars span
  // the grid instead of dropping tiles off the bottom.
  m_gridScroll = new QScrollArea(central);
  // NOT widget-resizable: we size the container ourselves (syncGridContainerSize)
  // to max(viewport, whole-grid-minimum), so the scroll area owns the only
  // scrollbars and no tile is ever shrunk into growing its own.
  m_gridScroll->setWidgetResizable(false);
  m_gridScroll->setFrameShape(QFrame::NoFrame);
  m_gridScroll->setStyleSheet(QStringLiteral(
      "QScrollBar:vertical{width:8px;margin:0;}"
      "QScrollBar:horizontal{height:8px;margin:0;}"
      "QScrollBar::add-line,QScrollBar::sub-line{width:0;height:0;}"));
  m_gridScroll->setWidget(m_gridContainer);
  m_gridScroll->viewport()->installEventFilter(this); // track viewport resizes

  m_displayStack = new QStackedWidget(central);
  m_displayStack->setSizePolicy(expanding);
  m_displayStack->addWidget(m_accountStack);   // page 0: tabs
  m_displayStack->addWidget(m_gridScroll);     // page 1: grid (scrollable)

  if (tabsInTitleBar) {
    // Chrome-style: the tab strip IS the title bar, which buys back the whole
    // 34px the separate bar was costing. The two stay separate widgets on
    // purpose — Grid view hides the strip, and a window still needs its
    // minimise/maximise/close buttons when it does.
    auto *titleRow = new QHBoxLayout;
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->setSpacing(0);
    titleRow->addWidget(m_accountBar, 0);
    titleRow->addWidget(
        new CustomTitleBar(this, central, CustomTitleBar::Mode::Merged), 1);
    layout->addLayout(titleRow);
  } else {
    layout->addWidget(m_accountBar);
  }

  m_offlineBanner = new QFrame(central);
  m_offlineBanner->setObjectName(QStringLiteral("offlineBanner"));
  m_offlineBanner->setStyleSheet(QStringLiteral(
      "QFrame#offlineBanner{background:#fff3cd;color:#664d03;"
      "border-bottom:1px solid #ffecb5;}"
      "QFrame#offlineBanner QPushButton{padding:2px 8px;}"));
  auto *bannerLayout = new QHBoxLayout(m_offlineBanner);
  bannerLayout->setContentsMargins(10, 4, 10, 4);
  auto *bannerLabel = new QLabel(
      tr("Connection to WhatsApp Web lost. Reconnecting…"), m_offlineBanner);
  auto *retryBtn = new QPushButton(tr("Retry now"), m_offlineBanner);
  auto *dismissBtn = new QPushButton(tr("Dismiss"), m_offlineBanner);
  bannerLayout->addWidget(bannerLabel, 1);
  bannerLayout->addWidget(retryBtn);
  bannerLayout->addWidget(dismissBtn);
  connect(retryBtn, &QPushButton::clicked, this, [this]() {
    if (m_offlineBanner)
      m_offlineBanner->hide();
    if (m_webEngine)
      m_webEngine->triggerPageAction(QWebEnginePage::ReloadAndBypassCache);
  });
  connect(dismissBtn, &QPushButton::clicked, m_offlineBanner, &QWidget::hide);
  m_offlineBanner->hide();
  layout->addWidget(m_offlineBanner);

  layout->addWidget(m_displayStack);

  // In frameless mode there is no native resize edge. This used to be a single
  // QSizeGrip in the bottom-right corner — one grab region out of the eight a
  // normal window has. WindowResizer restores all eight; the margin below is the
  // border strip it watches, and it has to belong to `central` rather than to any
  // child, or the web view would swallow the mouse events.
  if (CustomTitleBar::isEnabled()) {
    layout->setContentsMargins(WindowResizer::kBorder, WindowResizer::kBorder,
                               WindowResizer::kBorder, WindowResizer::kBorder);
    WindowResizer::install(central, this);
  }

  setCentralWidget(central);

  m_accountBar->setAcceptDrops(true); // the main strip accepts dropped tabs

  // Each account tab stores its stable account id in tab data; the "+" tab has
  // no data. Detached accounts live in their own windows, not on this strip.
  connect(m_accountBar, &QTabBar::currentChanged, this, [this](int tabIndex) {
    if (tabIndex < 0)
      return;
    const QVariant data = m_accountBar->tabData(tabIndex);
    if (!data.isValid()) { // the "+" affordance
      promptAddAccount();
      return;
    }
    const int index = accountIndexForId(data.toString());
    if (index >= 0)
      setActiveAccount(index);
  });
  connect(m_accountBar, &QTabBar::customContextMenuRequested, this,
          [this](const QPoint &pos) {
            execAccountTabMenu(m_accountBar, pos, nullptr);
          });

  // A tab drag ended -> route by what it landed on (strip already handled it,
  // another window's body, or empty space).
  connect(m_accountBar, &AccountTabBar::dragReleased, this,
          [this](const QString &id, const QPoint &globalPos) {
            // Defer: we are inside the tab bar's event handling; let it unwind
            // before rebuilding the tabs.
            QTimer::singleShot(0, this, [this, id, globalPos]() {
              onTabDragReleased(id, globalPos);
            });
          });

  // Drop a tab onto the main strip -> dock that account here at the slot
  // (bring a detached account back in). Within-strip reordering is handled by
  // tabMoved below, since QTabBar slides those tabs itself.
  connect(m_accountBar, &AccountTabBar::accountDropped, this,
          [this](const QString &id, int insertSlot) {
            m_tabDropHandledByStrip = true; // consumed here; skip geometry routing
            QTimer::singleShot(0, this, [this, id, insertSlot]() {
              dockAccountToMainAt(id, insertSlot);
            });
          });

  // The user slid a tab within the strip: keep the "+" affordance last and
  // re-derive the docked account order from the new tab order.
  connect(m_accountBar, &QTabBar::tabMoved, this, [this](int, int) {
    if (m_reorderingTabs)
      return;
    int plusTab = -1;
    for (int t = 0; t < m_accountBar->count(); ++t)
      if (!m_accountBar->tabData(t).isValid()) {
        plusTab = t;
        break;
      }
    if (plusTab >= 0 && plusTab != m_accountBar->count() - 1) {
      m_reorderingTabs = true;
      m_accountBar->moveTab(plusTab, m_accountBar->count() - 1);
      m_reorderingTabs = false;
    }
    reorderWindowFromStrip(nullptr);
  });
}

void MainWindow::showCommandPalette() {
  QList<CommandPalette::Command> cmds;

  // Every menu/keyboard action, by its (cleaned) text.
  const QList<QAction *> actions = {
      m_reloadAction,      m_minimizeAction,  m_restoreAction,
      m_findChatAction,
      m_lockAction,        m_muteAction,      m_fullscreenAction,
      m_openUrlAction,     m_scheduledMessagesAction, m_toggleThemeAction,
      m_chatListStripAction, m_settingsAction, m_aboutAction,
      m_checkUpdatesAction,
      m_translateSelectionAction, m_translateComposerAction,
      m_exportChatAction, m_exportChatsAction, m_searchExportsAction,
      m_awaitingReplyAction,
      m_unreadInboxAction,
      m_aiSummarizeAction, m_aiImproveAction,
      m_aiSuggestAction,   m_aiUnreadDigestAction,
      m_aiFormalAction,    m_aiFriendlyAction, m_aiShorterAction,
      m_dndAction,         m_dnd1hAction,     m_dnd2hAction,
      m_dndMorningAction,
      m_remind1hAction,    m_remind3hAction,  m_remindTomorrowAction,
      m_viewTabsAction,    m_viewGridAction,  m_spellNextAction,
      m_quitAction};
  for (QAction *a : actions) {
    if (!a)
      continue;
    QString label = a->text();
    label.remove(QLatin1Char('&')); // strip mnemonics
    cmds.append({label, [a]() { a->trigger(); }});
  }

  // Switch to each account.
  for (int i = 0; i < m_accounts.size(); ++i) {
    const QString name = m_accounts[i].name;
    cmds.append({tr("Switch to account: %1").arg(name),
                 [this, i]() { setActiveAccount(i); }});
  }
  cmds.append({tr("Add account…"), [this]() { promptAddAccount(); }});
  cmds.append({tr("Quick message…"), [this]() { showQuickCompose(); }});
  cmds.append({NotificationRules::dndOnScreenLock()
                   ? tr("Disable DND on screen lock")
                   : tr("Enable DND on screen lock"),
               []() {
                 NotificationRules::setDndOnScreenLock(
                     !NotificationRules::dndOnScreenLock());
               }});
  cmds.append({AutoReply::autoEnableOnScreenLock()
                   ? tr("Disable auto-reply on screen lock")
                   : tr("Enable auto-reply on screen lock"),
               []() {
                 AutoReply::setAutoEnableOnScreenLock(
                     !AutoReply::autoEnableOnScreenLock());
               }});
  cmds.append({StorageInfo::autoPruneCacheDays() > 0
                   ? tr("Disable 30-day cache auto-cleanup")
                   : tr("Enable 30-day cache auto-cleanup"),
               [this]() {
                 const bool enabling = StorageInfo::autoPruneCacheDays() <= 0;
                 StorageInfo::setAutoPruneCacheDays(enabling ? 30 : 0);
                 if (enabling && m_webEngine && m_webEngine->page() &&
                     m_webEngine->page()->profile()) {
                   StorageInfo::pruneCacheOlderThan(
                       m_webEngine->page()->profile()->cachePath(), 30);
                 }
               }});
  cmds.append({tr("Annotate & paste image…"), [this]() {
                 QImage img = QApplication::clipboard()
                                  ? QApplication::clipboard()->image()
                                  : QImage();
                 if (img.isNull()) {
                   const QString path = QFileDialog::getOpenFileName(
                       this, tr("Choose image to annotate"), QString(),
                       tr("Images (*.png *.jpg *.jpeg *.webp *.bmp);;All files (*)"));
                   if (path.isEmpty())
                     return;
                   img.load(path);
                 }
                 if (img.isNull())
                   return;
                 ImageAnnotatorDialog dlg(img, this);
                 if (dlg.exec() == QDialog::Accepted && m_webEngine) {
                   if (QApplication::clipboard())
                     QApplication::clipboard()->setImage(dlg.resultImage());
                   m_webEngine->triggerPageAction(QWebEnginePage::Paste);
                 }
               }});

  // Saved replies: insert the text straight into the message box.
  for (const CannedResponses::Response &r : CannedResponses::all()) {
    const QString text = r.text;
    cmds.append({tr("Insert: %1").arg(r.title), [this, text]() {
                   if (m_webEngine && m_webEngine->page()) {
                     const QString clip = QApplication::clipboard()
                                              ? QApplication::clipboard()->text()
                                              : QString();
                     const QString expanded =
                         CannedResponses::expandVariables(text, QString(), clip);
                     m_webEngine->page()->runJavaScript(
                         CannedResponses::insertScript(expanded));
                   }
                 }});
  }

  // Parent to the focused window so the palette opens over whichever window the
  // user is in (main or a detached one), not always the main window.
  QWidget *host = QApplication::activeWindow();
  auto *palette = new CommandPalette(cmds, host ? host : this);
  palette->setAttribute(Qt::WA_DeleteOnClose);
  // Non-modal so a click outside dismisses it (CommandPalette closes itself on
  // deactivation); it runs commands through the stored lambdas, so no exec().
  palette->show();
  palette->raise();
  palette->activateWindow();

  // Populate listed chats asynchronously so the palette opens with zero lag.
  if (m_webEngine && m_webEngine->page()) {
    QPointer<CommandPalette> palGuard(palette);
    QPointer<QWebEngineView> viewGuard(m_webEngine);
    m_webEngine->page()->runJavaScript(
        ChatNav::listedChatsScript(40), [palGuard, viewGuard](const QVariant &v) {
          if (!palGuard || !viewGuard || !viewGuard->page())
            return;
          const QJsonDocument doc =
              QJsonDocument::fromJson(v.toString().toUtf8());
          if (!doc.isArray())
            return;
          QList<CommandPalette::Command> chatCmds;
          for (const QJsonValue &val : doc.array()) {
            const QJsonObject obj = val.toObject();
            const QString name = obj.value(QStringLiteral("name")).toString();
            const int count = obj.value(QStringLiteral("count")).toInt();
            if (name.isEmpty())
              continue;
            const QString label =
                count > 0 ? tr("Chat: %1 (%2)").arg(name).arg(count)
                          : tr("Chat: %1").arg(name);
            chatCmds.append({label, [viewGuard, name]() {
                               if (viewGuard && viewGuard->page())
                                 viewGuard->page()->runJavaScript(
                                     ChatNav::openChatByNameScript(name));
                             }});
          }
          palGuard->appendCommands(chatCmds);
        });
  }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
  if (m_gridScroll && watched == m_gridScroll->viewport() &&
      event->type() == QEvent::Resize)
    syncGridContainerSize();
  // About to be drawn is the real trigger for building a dormant account, and it
  // is the only one that catches every case. Switching tabs is not enough: a
  // detached window shows its own account without touching setActiveAccount(),
  // and grid mode draws every account at once, so both would otherwise paint a
  // blank view. Hooking the view's own visibility covers all of them, including
  // any future path that puts an account on screen.
  if (event->type() == QEvent::Show) {
    const int idx = accountIndexForView(watched);
    if (idx >= 0) {
      ensureAccountLoaded(idx);
      // Then rebuild the surface, whether or not the call above had anything to
      // do. Moving a QWebEngineView between top-level windows can leave its
      // native surface behind, and nothing else in the app is watching for that,
      // so an account torn into a new window came up black and stayed black
      // until it was docked and torn out again.
      //
      // It used to run only for an account that was already loaded, on the
      // reasoning that a page built right here would come up fresh anyway. A
      // second account then came up black too, and the window was pure black to
      // the pixel with "Compositor returned null texture" logged as it opened:
      // the view had no picture at all, which is a fact about the surface and
      // not about the page. Nothing in that says the load state should decide.
      //
      // The nudge is a hide/show on the next turn of the event loop, which makes
      // Qt build the surface again. It is one-shot per view: it causes another
      // Show, which lands back here, and without the guard that is an endless
      // loop — the same shape as the tint recursion.
      nudgeReparentedView(idx);
    }
  }
  return QMainWindow::eventFilter(watched, event);
}

WebView *MainWindow::addAccount(const QString &id, const QString &name,
                                bool load) {
  auto *view = new WebView(m_accountStack);
  view->accountId = id;
  view->addAction(m_minimizeAction);
  view->addAction(m_lockAction);
  view->addAction(m_quitAction);

  // Right-click menu: the discoverable path to Whatly's text actions, so they
  // need no shortcut or command palette. Composer actions appear in the message
  // box, selection actions when text is selected, chat actions always.
  view->setContextActions(
      {m_aiImproveAction, m_aiFormalAction, m_aiFriendlyAction,
       m_aiShorterAction, m_aiSuggestAction, m_translateComposerAction},
      {m_translateSelectionAction},
      {m_aiSummarizeAction, m_aiUnreadDigestAction, m_remind1hAction,
       m_remind3hAction, m_remindTomorrowAction, m_awaitingReplyAction,
       m_unreadInboxAction,
       m_exportChatAction, m_exportChatsAction, m_searchExportsAction});

  // Watched so that whatever eventually puts this view on screen — a tab switch,
  // grid mode, a detached window — builds the account first. See eventFilter().
  view->installEventFilter(this);
  m_accountStack->addWidget(view);
  m_accounts.append({id, name, view, 0});
  m_accounts.last().lastActive = QDateTime::currentDateTime();

  // The active view is the one the rest of MainWindow drives through
  // m_webEngine; without a page yet, point it here so the first account is
  // usable before its page finishes loading.
  if (!m_webEngine)
    m_webEngine = view;

  if (load)
    createPageFor(view, id);

  // In grid mode the new account joins the tiles right away.
  if (m_viewMode == ViewMode::Grid)
    relayoutGrid();
  return view;
}

void MainWindow::setActiveAccount(int index) {
  if (index < 0 || index >= m_accounts.size())
    return;
  if (m_accounts[index].window)
    return; // detached: it lives in its own window, not the main strip/stack
  // The account we are leaving starts its idle clock now.
  const QString globalTheme =
      SettingsManager::instance()
          .settings()
          .value(QStringLiteral("windowTheme"), QStringLiteral("light"))
          .toString();
  QString prevId;
  if (m_activeAccount >= 0 && m_activeAccount < m_accounts.size()) {
    m_accounts[m_activeAccount].lastActive = QDateTime::currentDateTime();
    prevId = m_accounts[m_activeAccount].id;
  }
  const QString prevEffective =
      AccountIdentity::effectiveTheme(prevId, globalTheme);
  m_activeAccount = index;
  m_webEngine = m_accounts[index].view;   // everything current-account flows through this
  m_accounts[index].lastActive = QDateTime::currentDateTime();
  // Opening a dormant account is when it comes into existence.
  ensureAccountLoaded(index);
  m_accountStack->setCurrentWidget(m_accounts[index].view);
  // Point the strip at the tab carrying this account's id.
  QSignalBlocker block(m_accountBar);
  const QString id = m_accounts[index].id;
  for (int t = 0; t < m_accountBar->count(); ++t) {
    const QVariant d = m_accountBar->tabData(t);
    if (d.isValid() && d.toString() == id) {
      m_accountBar->setCurrentIndex(t);
      break;
    }
  }
  // Remember the account, so the next start reopens here instead of always
  // falling back to the first tab. Guarded exactly like saveAccounts(): a layout
  // restore or the quit-time collapse of detached windows both drive this
  // function, and neither is the user choosing an account. Stored as a token
  // when it is the default account, whose real id is the empty string.
  if (!m_loadingLayout && !m_isQuitting) {
    const QString kDefault = QStringLiteral("__default__");
    SettingsManager::instance().settings().setValue(
        QStringLiteral("accounts/active"), id.isEmpty() ? kDefault : id);
  }
  // Re-point the lock overlay and refresh the title to the now-active account.
  setWindowTitle(accountTitle(m_activeAccount));
  if (AccountIdentity::effectiveTheme(id, globalTheme) != prevEffective)
    updateWindowTheme();
}

QString MainWindow::accountTitle(int idx) const {
  if (idx < 0 || idx >= m_accounts.size())
    return AppProfile::label().trimmed();
  const Account &a = m_accounts[idx];
  QString title = a.name;
  if (a.unread > 0)
    title += QStringLiteral(" (%1)").arg(a.unread);
  return title + AppProfile::label();
}

QWidget *MainWindow::windowShowingAccount(int idx) const {
  if (idx < 0 || idx >= m_accounts.size())
    return nullptr;
  const Account &a = m_accounts[idx];
  if (!a.window)
    return idx == m_activeAccount ? const_cast<MainWindow *>(this) : nullptr;
  AccountTabBar *bar = a.window->bar();
  if (!bar)
    return nullptr;
  // Validity first, as everywhere the strip is asked about an account: the "+"
  // affordance carries no tab data and the default account's id is the empty
  // string, so comparing ids alone would answer yes for the affordance.
  const QVariant data = bar->tabData(bar->currentIndex());
  return data.isValid() && data.toString() == a.id
             ? static_cast<QWidget *>(a.window.data())
             : nullptr;
}

int MainWindow::accountIndexForView(const QObject *view) const {
  for (int i = 0; i < m_accounts.size(); ++i)
    if (m_accounts[i].view == view)
      return i;
  return -1;
}

int MainWindow::accountIndexForId(const QString &id) const {
  for (int i = 0; i < m_accounts.size(); ++i)
    if (m_accounts[i].id == id)
      return i;
  return -1;
}

int MainWindow::focusedAccountIndex() const {
  // A detached window shows whatever its own stack is on. Its tab strip swaps
  // that stack directly and never sets m_activeAccount, so for any window other
  // than this one the app-wide "active" account is simply the wrong answer.
  if (auto *win =
          qobject_cast<DetachedAccountWindow *>(QApplication::activeWindow())) {
    const QWidget *shown = win->stack()->currentWidget();
    for (int i = 0; i < m_accounts.size(); ++i)
      if (m_accounts[i].view == shown)
        return i;
  }
  // The main window, or a key that arrived with no active window at all (a tray
  // menu item, say) — then the account this window is on is the best answer.
  if (m_activeAccount >= 0 && m_activeAccount < m_accounts.size())
    return m_activeAccount;
  return -1;
}

void MainWindow::captureAccountVersion(WebView *view) {
  const int idx = view ? accountIndexForView(view) : -1;
  QWebEnginePage *page = idx >= 0 ? pageOf(m_accounts[idx]) : nullptr;
  if (!page)
    return;
  QPointer<WebView> guarded(view);
  page->runJavaScript(
      QStringLiteral("(window.Debug && window.Debug.VERSION) || ''"),
      [this, guarded](const QVariant &result) {
        if (!guarded)
          return;
        const QString ver = result.toString();
        if (ver.isEmpty())
          return;
        const int idx = accountIndexForView(guarded);
        if (idx < 0)
          return;
        // Written to the log on every load, not only when it changes. WhatsApp Web
        // updates itself under the app without saying so, and which build an
        // account was running is the first thing worth knowing about a page that
        // misbehaved — afterwards, the log is the only place that can still say it.
        const QString was = m_accounts[idx].waVersion;
        // Named as the tab names it, so a line about one account out of four is
        // recognisable; by position when it has no name of its own.
        const QString who = m_accounts[idx].name.isEmpty()
                                ? QStringLiteral("account %1").arg(idx + 1)
                                : m_accounts[idx].name;
        qInfo().noquote()
            << QStringLiteral("whatly: %1 is on WhatsApp Web %2%3")
                   .arg(who, ver,
                        was.isEmpty() || was == ver
                            ? QString()
                            : QStringLiteral(" — was %1").arg(was));
        if (was == ver)
          return; // unchanged: nothing to relabel
        m_accounts[idx].waVersion = ver;
        refreshAccountTabs(); // also refreshes every detached window's strip
      });
}

QWebEnginePage *MainWindow::pageOf(const Account &a) {
  // Deliberately does not fall back to a.view->page(): QWebEngineView builds a
  // page on demand when asked for one it does not have, so a single stray call
  // on a dormant account would silently create a renderer bound to the default
  // profile — the opposite of what dormancy is for, and a session mix-up.
  return a.loaded && a.view ? a.view->page() : nullptr;
}

QString MainWindow::accountTabTooltip(const Account &acc) const {
  QString token;
  if (pageOf(acc))
    token = QUrlQuery(pageOf(acc)->url()).queryItemValue(QStringLiteral("v"));
  return accountTabTooltipText(acc.waVersion, token);
}

// Rebuild the tab labels: the account name, plus its own unread count, plus a
// trailing "+" tab. Cheap, and called only when something actually changed.
void MainWindow::refreshAccountTabs() {
  updateGridCaptions();
  // The Tabbed / Grid view options only make sense with more than one account.
  const bool multi = m_accounts.size() > 1;
  if (m_viewTabsAction)
    m_viewTabsAction->setVisible(multi);
  if (m_viewGridAction)
    m_viewGridAction->setVisible(multi);
  // In grid mode the strips are hidden and the views live in the tiles, so only
  // the captions (refreshed above) need updating.
  if (m_viewMode == ViewMode::Grid)
    return;
  if (!m_accountBar)
    return;
  QSignalBlocker block(m_accountBar);

  // Only accounts hosted in the main window get a tab here; detached ones live
  // in their own windows. Each tab stores its account index in tab data.
  QList<int> docked;
  for (int i = 0; i < m_accounts.size(); ++i)
    if (!m_accounts[i].window)
      docked.append(i);

  // Match the tab count incrementally (add/remove only when the set changes),
  // so a plain unread-count update just relabels and never flickers.
  const int wanted = docked.size() + 1; // + the trailing "+" affordance
  while (m_accountBar->count() > wanted)
    m_accountBar->removeTab(m_accountBar->count() - 1);
  while (m_accountBar->count() < wanted)
    m_accountBar->addTab(QString());

  int activeTab = 0;
  for (int t = 0; t < docked.size(); ++t) {
    const int i = docked[t];
    QString label = m_accounts[i].name;
    if (m_accounts[i].unread > 0)
      label += QStringLiteral("  (%1)").arg(m_accounts[i].unread);
    m_accountBar->setTabText(t, label);
    m_accountBar->setAccessibleTabName(
        t, m_accounts[i].unread > 0 ? tr("%1, %2 unread")
                                          .arg(m_accounts[i].name)
                                          .arg(m_accounts[i].unread)
                                    : m_accounts[i].name);
    m_accountBar->setTabIcon(
        t, AccountIdentity::colorDotIcon(AccountIdentity::color(m_accounts[i].id)));
    m_accountBar->setTabData(t, m_accounts[i].id); // stable id, drag identity
    m_accountBar->setTabToolTip(t, accountTabTooltip(m_accounts[i]));
    if (i == m_activeAccount)
      activeTab = t;
  }
  const int plus = docked.size();
  m_accountBar->setTabText(plus, QStringLiteral("  +  "));
  m_accountBar->setTabData(plus, QVariant()); // no data marks the "+" tab
  m_accountBar->setTabToolTip(plus, tr("Add another account"));

  // With more than one account the strip is the only way to reach the others,
  // so it is always up in tabbed mode (Grid hides it separately). With a single
  // account it is a row of chrome showing one tab, and the "+" it carries is
  // reachable from Ctrl+K, the command palette and the Add-account action — so
  // it stays out of the way unless asked for.
  m_accountBar->setVisible(viewMode() != ViewMode::Grid &&
                           (docked.size() > 1 || alwaysShowAccountTabs()));
  m_accountBar->setCurrentIndex(activeTab);

  refreshDetachedStrips(); // keep every detached window's strip in step too
}

void MainWindow::promptAddAccount(DetachedAccountWindow *target) {
  // Put the strip that was clicked back onto a real account: the click landed on
  // "+", which is not a page, and it must not be left selected if the dialog is
  // cancelled.
  if (target)
    refreshDetachedStrips();
  else
    setActiveAccount(m_activeAccount);

  bool ok = false;
  const QString name =
      QInputDialog::getText(this, tr("Add account"),
                            tr("Name for the new account:"), QLineEdit::Normal,
                            tr("Account %1").arg(m_accounts.size() + 1), &ok);
  if (!ok || name.trimmed().isEmpty())
    return;

  // A random, stable id keeps the storage directory name independent of the
  // display name, so renaming an account never moves its session.
  const QString id = Utils::generateRandomId(8);
  addAccount(id, name.trimmed(), true);
  saveAccounts();
  // The new account joins the window it was asked for. An explicit target is the
  // strip whose "+" was clicked; without one, fall back to the focused window,
  // which is what the tray action and the command palette go through.
  DetachedAccountWindow *focused =
      target ? target
             : (m_focusOrder.isEmpty() ? nullptr : m_focusOrder.first());
  if (focused) {
    moveAccountToWindow(id, focused, 1 << 20); // append into that window
  } else {
    refreshAccountTabs();
    setActiveAccount(accountIndexForId(id));
  }
  maybeShowDetachHint();
}

void MainWindow::renameAccount(int index) {
  if (index < 0 || index >= m_accounts.size())
    return;
  bool ok = false;
  const QString name = QInputDialog::getText(
      this, tr("Rename account"), tr("Account name:"), QLineEdit::Normal,
      m_accounts[index].name, &ok);
  if (!ok || name.trimmed().isEmpty())
    return;
  m_accounts[index].name = name.trimmed();
  saveAccounts();
  refreshAccountTabs(); // updates the label wherever the account is hosted
}

void MainWindow::removeAccount(int index) {
  // Only the default account (id "") is protected — it is the app's own session.
  // Any other account is removable regardless of its position (the old
  // `index <= 0` guard wrongly blocked whatever sat at m_accounts[0]).
  if (index < 0 || index >= m_accounts.size() || m_accounts[index].id.isEmpty())
    return;

  const QString activeId =
      (m_activeAccount >= 0 && m_activeAccount < m_accounts.size())
          ? m_accounts[m_activeAccount].id
          : QString();

  Account account = m_accounts.takeAt(index);
  DetachedAccountWindow *win = account.window;
  if (account.view) {
    account.view->setParent(nullptr); // out of whichever stack held it
    account.view->deleteLater();
  }
  // If that emptied a detached window, close it.
  if (win) {
    bool empty = true;
    for (const Account &a : m_accounts)
      if (a.window == win) {
        empty = false;
        break;
      }
    if (empty)
      destroyDetachedWindow(win);
  }

  // Restore the active account by id (indices shifted; it may even have been the
  // removed one), keeping it a docked account.
  m_activeAccount = accountIndexForId(activeId);
  if (m_activeAccount < 0 || m_accounts[m_activeAccount].window) {
    m_activeAccount = 0;
    for (int i = 0; i < m_accounts.size(); ++i)
      if (!m_accounts[i].window) {
        m_activeAccount = i;
        break;
      }
  }

  saveAccounts();
  refreshAccountTabs();
  setActiveAccount(m_activeAccount);
  if (m_viewMode == ViewMode::Grid)
    relayoutGrid();
  updateTrayUnread();
}

// The accounts list lives in the (process-level) settings, so it is per
// --profile: launching --profile=work has its own separate set of tabs. Stored
// as parallel id/name lists; the default account is implicit and always first.
void MainWindow::saveAccounts() {
  if (m_loadingLayout || m_isQuitting)
    return; // a restore is in progress, or we are collapsing windows to quit —
            // either way, don't clobber the saved state
  // Persist the accounts IN ORDER, including the default account's position. Its
  // real id is the empty string, which Windows' registry string lists can
  // silently truncate, so it is written as a token instead.
  QStringList ids, names;
  for (const Account &a : m_accounts) {
    ids << (a.id.isEmpty() ? QStringLiteral("__default__") : a.id);
    names << a.name;
  }
  QSettings &s = SettingsManager::instance().settings();
  s.setValue(QStringLiteral("accounts/ids"), ids);
  s.setValue(QStringLiteral("accounts/names"), names);
  saveWindowLayout();
}

void MainWindow::loadAccounts() {
  QSettings &s = SettingsManager::instance().settings();
  const QStringList ids = s.value(QStringLiteral("accounts/ids")).toStringList();
  const QStringList names =
      s.value(QStringLiteral("accounts/names")).toStringList();
  const QString kDefault = QStringLiteral("__default__");

  // With winding down enabled, accounts start dormant — no page, no renderer, no
  // download — and the one that ends up active is built by setActiveAccount()
  // below. The rest come into existence when the user first clicks them, which is
  // the same bargain the setting already makes for accounts that go idle later.
  // Off (the default), every account is built at startup exactly as before.
  const bool load = !Performance::suspendInactiveAccounts();

  if (ids.isEmpty()) {
    // Fresh install: just the default account.
    addAccount(QString(), tr("Account 1"), load);
  } else if (!ids.contains(kDefault)) {
    // Legacy save (before order-with-default): default implicit and first, then
    // the saved non-default accounts in order.
    addAccount(QString(), tr("Account 1"), load);
    for (int i = 0; i < ids.size(); ++i)
      addAccount(ids[i], names.value(i, tr("Account %1").arg(i + 2)), load);
  } else {
    // Recreate the saved order exactly, including where the default sits.
    for (int i = 0; i < ids.size(); ++i) {
      const QString id = (ids[i] == kDefault) ? QString() : ids[i];
      addAccount(id, names.value(i, tr("Account %1").arg(i + 1)), load);
    }
  }

  refreshAccountTabs();
  // Reopen on whichever account was active when the app last closed. Falls back
  // to the first tab when nothing is stored yet, or when that account has since
  // been removed.
  int active = 0;
  const QString wantedActive = s.value(QStringLiteral("accounts/active")).toString();
  if (!wantedActive.isEmpty()) {
    const int found =
        accountIndexForId(wantedActive == kDefault ? QString() : wantedActive);
    if (found >= 0)
      active = found;
  }
  setActiveAccount(active);
}

void MainWindow::execAccountTabMenu(AccountTabBar *bar, const QPoint &pos,
                                    DetachedAccountWindow *detached) {
  if (!bar)
    return;
  const int tabIndex = bar->tabAt(pos);
  if (tabIndex < 0)
    return;
  const QVariant data = bar->tabData(tabIndex);
  if (!data.isValid())
    return; // the "+" tab
  const int index = accountIndexForId(data.toString());
  if (index < 0)
    return;

  int hostCount = 0;
  for (const Account &a : m_accounts)
    if (a.window == detached)
      ++hostCount;

  const QString accId = m_accounts[index].id;
  QMenu menu;
  QAction *rename = menu.addAction(tr("Rename…"));
  QAction *detach = menu.addAction(tr("Open in own window"));
  detach->setEnabled(hostCount > 1);
  menu.addSeparator();
  QAction *setColor = menu.addAction(tr("Set accent color…"));
  QAction *clearColor = nullptr;
  if (AccountIdentity::color(accId).isValid())
    clearColor = menu.addAction(tr("Clear accent color"));
  QMenu *themeMenu = menu.addMenu(tr("Theme"));
  const QString currentTheme = AccountIdentity::theme(accId);
  QAction *themeDefault = themeMenu->addAction(tr("Default (follow app)"));
  themeDefault->setCheckable(true);
  themeDefault->setChecked(currentTheme.isEmpty());
  QAction *themeLight = themeMenu->addAction(tr("Light"));
  themeLight->setCheckable(true);
  themeLight->setChecked(currentTheme == QLatin1String("light"));
  QAction *themeDark = themeMenu->addAction(tr("Dark"));
  themeDark->setCheckable(true);
  themeDark->setChecked(currentTheme == QLatin1String("dark"));
  QAction *setSound = menu.addAction(tr("Set notification sound…"));
  QAction *clearSound = nullptr;
  if (!AccountIdentity::sound(accId).isEmpty())
    clearSound = menu.addAction(tr("Clear notification sound"));
  menu.addSeparator();
  QAction *remove = menu.addAction(tr("Remove account"));
  remove->setEnabled(!accId.isEmpty() && m_accounts.size() > 1);

  QAction *chosen = menu.exec(bar->mapToGlobal(pos));
  if (!chosen)
    return;
  if (chosen == rename) {
    renameAccount(index);
  } else if (chosen == detach) {
    if (detached)
      tearOutToNewWindow(accId, QPoint(-1, -1));
    else
      detachAccount(index);
  } else if (chosen == setColor) {
    const QColor current = AccountIdentity::color(accId);
    const QColor picked = QColorDialog::getColor(
        current.isValid() ? current : QColor(6, 207, 156), bar->window(),
        tr("Choose account accent color"));
    if (picked.isValid()) {
      AccountIdentity::setColor(accId, picked);
      refreshAccountTabs();
    }
  } else if (chosen == clearColor) {
    AccountIdentity::setColor(accId, QColor());
    refreshAccountTabs();
  } else if (chosen == themeDefault || chosen == themeLight ||
             chosen == themeDark) {
    const QString nextTheme = (chosen == themeLight)  ? QStringLiteral("light")
                              : (chosen == themeDark) ? QStringLiteral("dark")
                                                      : QString();
    AccountIdentity::setTheme(accId, nextTheme);
    applyPageTheme(pageOf(m_accounts[index]));
    updateWindowTheme();
  } else if (chosen == setSound) {
    const QString path = QFileDialog::getOpenFileName(
        bar->window(), tr("Choose notification sound"), QString(),
        tr("Audio files (*.wav *.ogg *.mp3 *.oga);;All files (*)"));
    if (!path.isEmpty())
      AccountIdentity::setSound(accId, path);
  } else if (chosen == clearSound) {
    AccountIdentity::setSound(accId, QString());
  } else if (chosen == remove) {
    removeAccount(index);
  }
}
