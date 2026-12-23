// Accounts in windows of their own, and the layout that brings them back.
#include "mainwindow.h"

#include "accounttabbar.h"
#include "common.h"
#include "detachedaccountwindow.h"
#include "settingsmanager.h"
#include "webview.h"

#include <QAction>
#include <QApplication>
#include <QMessageBox>
#include <QSet>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QWidget>

// A tab was dropped onto the main strip. Move that account into the main window
// at slot `insertSlot` among the docked tabs — either reordering a tab already
// here, or bringing a detached account back in. The just-dropped tab takes
// focus, since the drop is a deliberate placement.
void MainWindow::dockAccountToMainAt(const QString &id, int insertSlot) {
  const int idx0 = accountIndexForId(id);
  if (idx0 < 0)
    return;
  const bool wasDetached = (m_accounts[idx0].window != nullptr);

  // The account's current slot among docked tabs (only meaningful for a reorder
  // of a tab already on the main strip).
  int origSlot = -1;
  for (int i = 0, s = 0; i < m_accounts.size(); ++i) {
    if (m_accounts[i].window)
      continue;
    if (i == idx0) {
      origSlot = s;
      break;
    }
    ++s;
  }

  const QString activeId =
      (m_activeAccount >= 0 && m_activeAccount < m_accounts.size())
          ? m_accounts[m_activeAccount].id
          : QString();

  // Bring a detached account's view back into the main stack; close its source
  // window only if that leaves it empty (a window may hold several accounts).
  if (wasDetached) {
    DetachedAccountWindow *win = m_accounts[idx0].window;
    m_accounts[idx0].window = nullptr;
    if (m_accounts[idx0].view)
      m_accountStack->addWidget(m_accounts[idx0].view); // reparents back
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
  }

  // Removing the account shifts later docked slots left by one (reorder only).
  if (!wasDetached && origSlot >= 0 && insertSlot > origSlot)
    --insertSlot;

  Account acc = m_accounts.takeAt(idx0);
  QList<int> docked;
  for (int i = 0; i < m_accounts.size(); ++i)
    if (!m_accounts[i].window)
      docked.append(i);
  int target;
  if (insertSlot <= 0)
    target = docked.isEmpty() ? m_accounts.size() : docked.first();
  else if (insertSlot >= docked.size())
    target = docked.isEmpty() ? m_accounts.size() : docked.last() + 1;
  else
    target = docked[insertSlot];
  m_accounts.insert(target, acc);

  // Keep the previously-active account active, then focus the dropped tab.
  m_activeAccount = accountIndexForId(activeId);
  if (m_activeAccount < 0)
    m_activeAccount = 0;
  refreshAccountTabs();
  setActiveAccount(accountIndexForId(id));
  if (m_viewMode == ViewMode::Grid)
    relayoutGrid();
  updateTrayUnread();
  saveAccounts();
}

// After the user slides a tab, that window's strip is the source of truth.
// Re-derive the order of its accounts in m_accounts to match, leaving accounts
// in other windows in place. The strip already shows the new order, so no
// refresh. win == nullptr means the main window.
void MainWindow::reorderWindowFromStrip(DetachedAccountWindow *win) {
  AccountTabBar *bar = win ? win->bar() : m_accountBar;
  if (!bar)
    return;
  QStringList order; // account ids in this strip's current tab order
  for (int t = 0; t < bar->count(); ++t) {
    const QVariant d = bar->tabData(t);
    if (d.isValid())
      order << d.toString();
  }
  const QString activeId =
      (m_activeAccount >= 0 && m_activeAccount < m_accounts.size())
          ? m_accounts[m_activeAccount].id
          : QString();

  QList<Account> orderedMembers;
  for (const QString &id : order) {
    const int idx = accountIndexForId(id);
    if (idx >= 0 && m_accounts[idx].window == win)
      orderedMembers.append(m_accounts[idx]);
  }

  // Rebuild: accounts in other windows keep their positions; this window's
  // slots are filled in the new order.
  QList<Account> rebuilt;
  int di = 0;
  for (const Account &a : m_accounts) {
    if (a.window == win) {
      if (di < orderedMembers.size())
        rebuilt.append(orderedMembers[di++]);
    } else {
      rebuilt.append(a);
    }
  }
  if (rebuilt.size() != m_accounts.size())
    return; // counts disagree — leave things untouched rather than corrupt them

  m_accounts = rebuilt;
  m_activeAccount = accountIndexForId(activeId);
  if (m_activeAccount < 0)
    m_activeAccount = 0;
  saveAccounts();
}

// Menu / main-strip tear-off entry point.
void MainWindow::detachAccount(int index, QPoint dropGlobalPos) {
  if (index < 0 || index >= m_accounts.size())
    return;
  tearOutToNewWindow(m_accounts[index].id, dropGlobalPos);
}

// Create a fresh detached window and wire its strip's signals into the single
// coordinator (this MainWindow). It starts empty; the caller moves accounts in.
DetachedAccountWindow *MainWindow::createDetachedWindow() {
  auto *win = new DetachedAccountWindow;
  AccountTabBar *bar = win->bar();
  // Switch which account this window shows.
  connect(bar, &QTabBar::currentChanged, this, [this, win](int t) {
    if (t < 0)
      return;
    const QVariant d = win->bar()->tabData(t);
    if (!d.isValid()) { // the "+" affordance, same as on the main strip
      promptAddAccount(win);
      return;
    }
    const int idx = accountIndexForId(d.toString());
    if (idx >= 0 && m_accounts[idx].view) {
      win->stack()->setCurrentWidget(m_accounts[idx].view);
      win->setWindowTitle(accountTitle(idx));
    }
  });
  // A tab dropped onto this window's strip -> move that account in here.
  connect(bar, &AccountTabBar::accountDropped, this,
          [this, win](const QString &id, int slot) {
            m_tabDropHandledByStrip = true; // consumed here; skip geometry routing
            QTimer::singleShot(0, this, [this, win, id, slot]() {
              moveAccountToWindow(id, win, slot);
            });
          });
  // A tab drag ended over this window's strip -> route it the same way.
  connect(bar, &AccountTabBar::dragReleased, this,
          [this](const QString &id, const QPoint &pos) {
            QTimer::singleShot(0, this,
                               [this, id, pos]() { onTabDragReleased(id, pos); });
          });
  // A tab slid within this window's strip -> re-derive its order.
  connect(bar, &QTabBar::tabMoved, this, [this, win](int, int) {
    if (m_reorderingTabs)
      return;
    reorderWindowFromStrip(win);
  });
  // Right-click a tab in this window: rename / tear out / remove the account.
  connect(bar, &QWidget::customContextMenuRequested, this,
          [this, win](const QPoint &pos) {
            execAccountTabMenu(win->bar(), pos, win);
          });
  // Becoming active makes this window "main" (front of the focus order).
  connect(win, &DetachedAccountWindow::activated, this,
          [this, win]() { noteWindowFocused(win); });
  // The application-wide actions are carried by the main window, and Qt only
  // fires a shortcut while a window carrying it is up and active — so with the
  // main window hidden in the tray and this window in front, Ctrl+P and the rest
  // did nothing at all, which is the "one window is special" this PR is about.
  // Attaching the same actions here fixes that: a shortcut fires if ANY window
  // holding the action qualifies.
  //
  // Only the actions that are about the application. The ones that act on "the
  // current account" are deliberately left out: reload, zoom and fullscreen would
  // silently mean the main window's account rather than the one being looked at,
  // which is worse than the shortcut not working.
  // Find is the one account action that is safe to share, because it asks
  // focusedAccountIndex() which account the window with the keyboard is showing
  // instead of assuming the app-wide one. Reload, zoom and fullscreen have no
  // such answer yet, so they stay out.
  for (QAction *shared :
       {m_settingsAction, m_commandPaletteAction, m_aboutAction, m_quitAction,
        m_toggleThemeAction, m_muteAction, m_lockAction,
        m_scheduledMessagesAction, m_addAccountAction, m_chatListStripAction,
        m_findChatAction})
    if (shared)
      win->addAction(shared);
  // Moving/resizing the window updates the saved arrangement (debounced).
  connect(win, &DetachedAccountWindow::geometryChanged, this, [this]() {
    if (m_layoutSaveTimer)
      m_layoutSaveTimer->start();
  });
  // Minimised, put away or brought back: its accounts are unloaded or built
  // again with it, the same as the main window's (issue #25). It is a peer window
  // here as everywhere else — an account being watched on its own is exactly the
  // one that must not be unloaded because the main window went away.
  connect(win, &DetachedAccountWindow::visibilityChanged, this,
          [this]() { noteWindowVisibilityChanged(); });
  // Closing the window docks its accounts back into the front-most survivor.
  connect(win, &DetachedAccountWindow::closed, this,
          [this, win]() { closeDetachedWindow(win); });
  return win;
}

void MainWindow::noteWindowFocused(DetachedAccountWindow *win) {
  m_focusOrder.removeAll(win);
  m_focusOrder.prepend(win); // most-recently-focused first; front is "main"
  refreshWindowsMenu();      // the numbering IS this order
}

void MainWindow::destroyDetachedWindow(DetachedAccountWindow *win) {
  if (!win)
    return;
  m_focusOrder.removeAll(win);
  refreshWindowsMenu(); // one window fewer to offer
  win->disconnect(this);
  win->deleteLater();
}

// A tab drag ended. If a strip already consumed it (positional dock/move), the
// flag is set and we do nothing. Otherwise route by geometry: dropped on another
// Whatly window's body → move it there (appended after its rightmost tab); on
// its own window → leave it; clear of every window → move/tear off at the cursor.
void MainWindow::onTabDragReleased(const QString &id, QPoint globalPos) {
  if (m_tabDropHandledByStrip) {
    m_tabDropHandledByStrip = false;
    return;
  }

  const int idx = accountIndexForId(id);
  if (idx < 0)
    return;
  DetachedAccountWindow *cur = m_accounts[idx].window;

  QWidget *under = QApplication::widgetAt(globalPos);
  QWidget *top = under ? under->window() : nullptr;
  DetachedAccountWindow *targetWin = qobject_cast<DetachedAccountWindow *>(top);
  const int append = 1 << 20; // a slot past the end → rightmost

  if (top == this) { // dropped on the main window's body
    if (cur != nullptr)
      dockAccountToMainAt(id, append);
    return; // already in main → nothing to do
  }
  if (targetWin) { // dropped on a detached window's body
    if (cur == targetWin)
      return; // already there
    // moveAccountToWindow absorbs the target into the main window when this is
    // the main window's last tab, so the main window never empties.
    moveAccountToWindow(id, targetWin, append);
    return;
  }
  // Clear of every Whatly window → tear off a new one (or, for a lone tab, move
  // its whole window) at the cursor.
  tearOutToNewWindow(id, globalPos);
}

// Tear the account with `id` off into a brand-new window near `pos`, wherever it
// currently lives. If it is the ONLY tab in its window there is nothing to tear
// off: just move that whole window to the drop point (keeping its size), so the
// tab lands under the cursor and no window is created or emptied.
void MainWindow::tearOutToNewWindow(const QString &id, QPoint pos) {
  const int idx = accountIndexForId(id);
  if (idx < 0 || !m_accounts[idx].view)
    return;
  DetachedAccountWindow *src = m_accounts[idx].window; // null = the main window
  int siblings = 0;
  for (const Account &a : m_accounts)
    if (a.window == src)
      ++siblings;
  if (siblings < 2) {
    if (pos.x() >= 0)
      (src ? static_cast<QWidget *>(src) : static_cast<QWidget *>(this))
          ->move(pos - QPoint(40, 20));
    return;
  }
  auto *win = createDetachedWindow();
  if (pos.x() >= 0)
    win->move(pos - QPoint(40, 20));
  moveAccountToWindow(id, win, 0); // reparents the view in, shows + raises it
}

// The one account mover for a DETACHED target (the main window is
// dockAccountToMainAt's job). Reparents the view, updates ownership, reorders
// within the target, closes an emptied source window, and focuses the result.
void MainWindow::moveAccountToWindow(const QString &id,
                                     DetachedAccountWindow *targetWin, int slot) {
  if (!targetWin) {
    dockAccountToMainAt(id, slot);
    return;
  }
  const int idx0 = accountIndexForId(id);
  if (idx0 < 0 || !m_accounts[idx0].view)
    return;
  DetachedAccountWindow *sourceWin = m_accounts[idx0].window;

  // If this is the main window's LAST docked tab being dropped into a detached
  // window, moving it out would empty the main window. Instead the main window
  // absorbs the target (takes its place and its tabs); the target is destroyed.
  if (!sourceWin) {
    int dockedMain = 0;
    for (const Account &a : m_accounts)
      if (!a.window)
        ++dockedMain;
    if (dockedMain == 1) {
      absorbWindowIntoMain(targetWin, id, slot);
      return;
    }
  }

  WebView *view = m_accounts[idx0].view;
  const bool sameWindow = (sourceWin == targetWin);

  int origSlot = -1;
  if (sameWindow)
    for (int i = 0, s = 0; i < m_accounts.size(); ++i) {
      if (m_accounts[i].window != targetWin)
        continue;
      if (i == idx0) {
        origSlot = s;
        break;
      }
      ++s;
    }

  const QString mainActiveId =
      (m_activeAccount >= 0 && m_activeAccount < m_accounts.size())
          ? m_accounts[m_activeAccount].id
          : QString();

  targetWin->stack()->addWidget(view); // reparents the view into the target
  m_accounts[idx0].window = targetWin;

  if (sameWindow && origSlot >= 0 && slot > origSlot)
    --slot;

  Account acc = m_accounts.takeAt(idx0);
  QList<int> members;
  for (int i = 0; i < m_accounts.size(); ++i)
    if (m_accounts[i].window == targetWin)
      members.append(i);
  int target;
  if (slot <= 0)
    target = members.isEmpty() ? m_accounts.size() : members.first();
  else if (slot >= members.size())
    target = members.isEmpty() ? m_accounts.size() : members.last() + 1;
  else
    target = members[slot];
  m_accounts.insert(target, acc);

  // The main window's active account may have just moved out; keep it valid.
  m_activeAccount = accountIndexForId(mainActiveId);
  if (m_activeAccount < 0 || m_accounts[m_activeAccount].window) {
    m_activeAccount = 0;
    for (int i = 0; i < m_accounts.size(); ++i)
      if (!m_accounts[i].window) {
        m_activeAccount = i;
        break;
      }
  }

  // Close the source window if it is now empty.
  if (sourceWin && !sameWindow) {
    bool empty = true;
    for (const Account &a : m_accounts)
      if (a.window == sourceWin) {
        empty = false;
        break;
      }
    if (empty)
      destroyDetachedWindow(sourceWin);
  }

  refreshAccountTabs(); // main + all detached strips
  setActiveAccount(m_activeAccount);

  // Focus the moved account in its target window.
  targetWin->stack()->setCurrentWidget(view);
  {
    AccountTabBar *bar = targetWin->bar();
    QSignalBlocker b(bar);
    for (int t = 0; t < bar->count(); ++t)
      if (bar->tabData(t).toString() == id) {
        bar->setCurrentIndex(t);
        break;
      }
  }
  if (const int mi = accountIndexForId(id); mi >= 0)
    targetWin->setWindowTitle(accountTitle(mi));
  targetWin->show();
  targetWin->raise();
  targetWin->activateWindow();
  if (view)
    view->setFocus(Qt::OtherFocusReason);
  // A tear-off/dock happens mid-interaction (a drag, or a menu closing), and
  // Windows tends to keep focus on the source window then. Re-assert focus once
  // the current event has unwound so the new/target window really comes forward.
  QTimer::singleShot(0, targetWin, [targetWin]() {
    targetWin->raise();
    targetWin->activateWindow();
  });
  if (m_viewMode == ViewMode::Grid)
    relayoutGrid();
  updateTrayUnread();
  saveAccounts();
}

// The main window's last tab was dropped into `win`. We never leave the main
// window empty, and cannot destroy it (it owns the tray and app-level state), so
// the main window ABSORBS `win`: it takes `win`'s geometry and all of its tabs,
// with the dragged account inserted at `slot` (rightmost when past the end), in
// that order. `win` is then destroyed. To the user the window they dropped onto
// simply "becomes" the main window, tabs in the intended order.
void MainWindow::absorbWindowIntoMain(DetachedAccountWindow *win,
                                      const QString &movedId, int slot) {
  if (!win)
    return;
  // The merged tab order: `win`'s accounts, with the dragged account inserted at
  // the drop slot.
  QStringList order;
  for (const Account &a : m_accounts)
    if (a.window == win)
      order << a.id;
  order.insert(qBound(0, slot, order.size()), movedId);

  const QRect geom = win->geometry();

  // Re-home each of those accounts into the main window: reparent its view into
  // the main stack and clear its window pointer.
  for (const QString &aid : order) {
    const int i = accountIndexForId(aid);
    if (i < 0)
      continue;
    if (m_accounts[i].view)
      m_accountStack->addWidget(m_accounts[i].view);
    m_accounts[i].window = nullptr;
  }

  // Reorder m_accounts so the (now all-docked) merged accounts follow `order`;
  // accounts still in OTHER detached windows keep their positions.
  QList<Account> rebuilt;
  int di = 0;
  for (const Account &a : m_accounts) {
    if (!a.window && di < order.size()) {
      const int i = accountIndexForId(order[di++]);
      rebuilt.append(m_accounts[i]);
    } else {
      rebuilt.append(a);
    }
  }
  if (rebuilt.size() == m_accounts.size())
    m_accounts = rebuilt;

  win->hide();
  destroyDetachedWindow(win); // views already reparented out; safe to dispose

  // The main window takes the absorbed window's place and shows the dragged tab
  // (the deliberate drop target) as active.
  setGeometry(geom);
  m_activeAccount = accountIndexForId(movedId);
  if (m_activeAccount < 0)
    m_activeAccount = 0;
  refreshAccountTabs();
  setActiveAccount(m_activeAccount);
  show();
  raise();
  activateWindow();
  if (m_viewMode == ViewMode::Grid)
    relayoutGrid();
  updateTrayUnread();
  saveAccounts();
}

// A detached window is closing: dock all of its accounts back into the main
// window (without stealing focus), then dispose of the window.
void MainWindow::closeDetachedWindow(DetachedAccountWindow *win) {
  if (!win)
    return;
  win->disconnect(this); // no further signals while we dismantle it
  m_focusOrder.removeAll(win);
  // Dock the accounts into the most-recently-focused surviving window (front of
  // the focus order); nullptr means the main window. No focus steal — the tabs
  // arrive in the background, since the window was closed to get it out of sight.
  DetachedAccountWindow *target =
      m_focusOrder.isEmpty() ? nullptr : m_focusOrder.first();
  if (target == win)
    target = nullptr;
  QStringList ids;
  for (const Account &a : m_accounts)
    if (a.window == win)
      ids << a.id;
  for (const QString &id : ids) {
    const int idx = accountIndexForId(id);
    if (idx < 0 || !m_accounts[idx].view)
      continue;
    if (target)
      target->stack()->addWidget(m_accounts[idx].view);
    else
      m_accountStack->addWidget(m_accounts[idx].view);
    m_accounts[idx].window = target;
  }
  win->deleteLater();
  refreshAccountTabs();
  setActiveAccount(m_activeAccount);
  if (m_viewMode == ViewMode::Grid)
    relayoutGrid();
  updateTrayUnread();
  saveAccounts();
}

// Rebuild every detached window's tab strip from m_accounts (labels, order,
// which tab is current), keeping each window's shown view in step.
void MainWindow::refreshDetachedStrips() {
  QSet<DetachedAccountWindow *> wins;
  for (const Account &a : m_accounts)
    if (a.window)
      wins.insert(a.window);
  for (DetachedAccountWindow *win : wins) {
    AccountTabBar *bar = win->bar();
    if (!bar)
      continue;
    QSignalBlocker block(bar);
    QList<int> members;
    for (int i = 0; i < m_accounts.size(); ++i)
      if (m_accounts[i].window == win)
        members.append(i);
    // Mirror the main strip: one tab per member plus a trailing "+", so adding
    // an account is reachable from a detached window too rather than only from
    // the main one.
    const int wanted = members.size() + 1;
    while (bar->count() > wanted)
      bar->removeTab(bar->count() - 1);
    while (bar->count() < wanted)
      bar->addTab(QString());
    QWidget *current = win->stack()->currentWidget();
    int activeTab = 0;
    for (int t = 0; t < members.size(); ++t) {
      const int i = members[t];
      QString label = m_accounts[i].name;
      if (m_accounts[i].unread > 0)
        label += QStringLiteral("  (%1)").arg(m_accounts[i].unread);
      bar->setTabText(t, label);
      bar->setTabIcon(
          t, AccountIdentity::colorDotIcon(AccountIdentity::color(m_accounts[i].id)));
      bar->setTabData(t, m_accounts[i].id);
      bar->setTabToolTip(t, accountTabTooltip(m_accounts[i]));
      if (m_accounts[i].view == current)
        activeTab = t;
    }
    const int plus = members.size();
    bar->setTabText(plus, QStringLiteral("  +  "));
    bar->setTabData(plus, QVariant()); // no data marks the "+" tab
    bar->setTabToolTip(plus, tr("Add another account"));
    if (!members.isEmpty()) {
      bar->setCurrentIndex(activeTab);
      const int i = members[qBound(0, activeTab, members.size() - 1)];
      win->stack()->setCurrentWidget(m_accounts[i].view);
      win->setWindowTitle(accountTitle(i));
    }
  }
}

// A one-shot tip, shown the first time the user ends up with more than one
// account (which is also the first time the tab bar becomes visible), pointing
// out that a tab can be pulled into its own window.
void MainWindow::maybeShowDetachHint() {
  QSettings &s = SettingsManager::instance().settings();
  if (s.value(QStringLiteral("hints/detachTabShown"), false).toBool())
    return;
  s.setValue(QStringLiteral("hints/detachTabShown"), true);
  QMessageBox::information(
      this, tr("Tip: give an account its own window"),
      tr("You now have more than one account, shown as tabs along the top.\n\n"
         "You can pull any account out into its own window: right-click its tab "
         "and choose “Open in own window”. Close that window to dock the "
         "account back as a tab."));
}

// Alongside the account list, record where each account is shown: "main" or the
// index of a detached window, plus each detached window's geometry and active
// tab. This is saved ALWAYS (on every tab move and window geometry change), not
// only when the user opted in — the "rememberWindowLayout" toggle only decides
// whether restoreWindowLayout REBUILDS the windows or collapses them on start.
// The default account's empty id is written as a token (see saveAccounts).
void MainWindow::saveWindowLayout() {
  if (m_loadingLayout || m_isQuitting)
    return; // mid-restore, or collapsing windows to quit: don't clobber the save
  QSettings &s = SettingsManager::instance().settings();
  s.beginGroup(QStringLiteral("windowLayout"));
  const QString kDefault = QStringLiteral("__default__");
  const auto token = [&](const QString &id) {
    return id.isEmpty() ? kDefault : id;
  };

  // Detached windows in a stable first-seen order.
  QList<DetachedAccountWindow *> wins;
  for (const Account &a : m_accounts)
    if (a.window && !wins.contains(a.window))
      wins.append(a.window);

  // assign[i] tells where account i (in m_accounts / accounts-ids order) lives.
  QStringList assign;
  for (const Account &a : m_accounts)
    assign << (a.window ? QStringLiteral("d%1").arg(wins.indexOf(a.window))
                        : QStringLiteral("main"));

  QStringList geoms, actives;
  for (DetachedAccountWindow *w : wins) {
    const QRect g = w->geometry();
    geoms << QStringLiteral("%1,%2,%3,%4")
                 .arg(g.x())
                 .arg(g.y())
                 .arg(g.width())
                 .arg(g.height());
    QString activeId = kDefault;
    QWidget *cur = w->stack() ? w->stack()->currentWidget() : nullptr;
    for (const Account &a : m_accounts)
      if (a.window == w && a.view == cur) {
        activeId = token(a.id);
        break;
      }
    actives << activeId;
  }

  QString mainActive = kDefault;
  if (m_activeAccount >= 0 && m_activeAccount < m_accounts.size() &&
      !m_accounts[m_activeAccount].window)
    mainActive = token(m_accounts[m_activeAccount].id);

  s.setValue(QStringLiteral("present"), !wins.isEmpty());
  s.setValue(QStringLiteral("assign"), assign);
  s.setValue(QStringLiteral("detachedGeoms"), geoms);
  s.setValue(QStringLiteral("detachedActives"), actives);
  s.setValue(QStringLiteral("mainActive"), mainActive);

  // Grid view: remember the user's dragged tile sizes + grid window size, but
  // only while they have actually customized it (otherwise the tiles are
  // distributed equally on every entry).
  s.setValue(QStringLiteral("gridCustomized"), m_gridCustomized);
  if (m_gridCustomized) {
    s.setValue(QStringLiteral("gridGeom"),
               QStringLiteral("%1,%2,%3,%4")
                   .arg(m_gridSavedGeom.x())
                   .arg(m_gridSavedGeom.y())
                   .arg(m_gridSavedGeom.width())
                   .arg(m_gridSavedGeom.height()));
    QStringList rows, cols;
    for (int v : m_gridSavedRows)
      rows << QString::number(v);
    for (int v : m_gridSavedCols)
      cols << QString::number(v);
    s.setValue(QStringLiteral("gridRows"), rows);
    s.setValue(QStringLiteral("gridCols"), cols);
  } else {
    s.remove(QStringLiteral("gridGeom"));
    s.remove(QStringLiteral("gridRows"));
    s.remove(QStringLiteral("gridCols"));
  }
  s.endGroup();
}

// Order the (single-window) tabs as if each non-main window had been closed in
// ordinal order: the main window's accounts first (in their saved order), then
// window d0's, then d1's, and so on. Used when we come up collapsed (the toggle
// is off, the crash guard fired, or the save no longer matches), so the tab
// positions the user arranged are preserved even without separate windows. All
// accounts are already docked in the main window at this point; only the order
// of m_accounts changes.
void MainWindow::collapseToOrdinalOrder(const QStringList &assign) {
  if (assign.size() != m_accounts.size())
    return;
  int maxK = -1;
  for (const QString &a : assign)
    if (a.startsWith(QLatin1Char('d'))) {
      bool ok = false;
      const int k = a.mid(1).toInt(&ok);
      if (ok && k > maxK)
        maxK = k;
    }
  QStringList tokens;
  tokens << QStringLiteral("main");
  for (int k = 0; k <= maxK; ++k)
    tokens << QStringLiteral("d%1").arg(k);

  QList<Account> rebuilt;
  for (const QString &tok : tokens)
    for (int i = 0; i < m_accounts.size(); ++i)
      if (assign.at(i) == tok)
        rebuilt.append(m_accounts[i]);
  // Paranoia: append anything an unrecognised token left out, unchanged.
  if (rebuilt.size() != m_accounts.size())
    for (int i = 0; i < m_accounts.size(); ++i) {
      bool seen = false;
      for (const Account &a : rebuilt)
        if (a.id == m_accounts[i].id) {
          seen = true;
          break;
        }
      if (!seen)
        rebuilt.append(m_accounts[i]);
    }
  if (rebuilt.size() == m_accounts.size())
    m_accounts = rebuilt;
}

// Apply the always-saved window arrangement after loadAccounts has created all
// accounts (initially docked in the main window). The "rememberWindowLayout"
// toggle decides whether to REBUILD the detached windows or come up collapsed
// (preserving tab order via collapseToOrdinalOrder). A crash guard
// (restoreInProgress) skips the rebuild once after a run that didn't settle,
// without ever discarding the saved layout.
void MainWindow::restoreWindowLayout() {
  QSettings &s = SettingsManager::instance().settings();
  s.beginGroup(QStringLiteral("windowLayout"));
  const bool present = s.value(QStringLiteral("present"), false).toBool();
  const bool crashed =
      s.value(QStringLiteral("restoreInProgress"), false).toBool();
  const QStringList assign = s.value(QStringLiteral("assign")).toStringList();
  const QStringList geoms = s.value(QStringLiteral("detachedGeoms")).toStringList();
  const QStringList actives =
      s.value(QStringLiteral("detachedActives")).toStringList();
  const QString mainActive = s.value(QStringLiteral("mainActive")).toString();
  const bool gridCustomized =
      s.value(QStringLiteral("gridCustomized"), false).toBool();
  const QString gridGeom = s.value(QStringLiteral("gridGeom")).toString();
  const QStringList gridRows = s.value(QStringLiteral("gridRows")).toStringList();
  const QStringList gridCols = s.value(QStringLiteral("gridCols")).toStringList();
  s.endGroup();

  const bool remember =
      s.value(QStringLiteral("rememberWindowLayout"), false).toBool();

  // Grid tile sizes are remembered only when opted in — independent of whether
  // any window was detached, so load them before the present() early-out.
  if (remember && gridCustomized) {
    m_gridCustomized = true;
    const QStringList p = gridGeom.split(QLatin1Char(','));
    if (p.size() == 4)
      m_gridSavedGeom =
          QRect(p[0].toInt(), p[1].toInt(), p[2].toInt(), p[3].toInt());
    m_gridSavedRows.clear();
    for (const QString &v : gridRows)
      m_gridSavedRows << v.toInt();
    m_gridSavedCols.clear();
    for (const QString &v : gridCols)
      m_gridSavedCols << v.toInt();
  }

  if (!present)
    return; // no multi-window layout was ever saved; the single window is fine

  if (crashed) {
    // The previous rebuild never settled (most likely it crashed). Skip it once
    // and clear the flag so the next start tries again; the layout is untouched.
    s.setValue(QStringLiteral("windowLayout/restoreInProgress"), false);
    s.sync();
  }

  const bool sizeOk = (assign.size() == m_accounts.size());
  if (!remember || crashed || !sizeOk) {
    // Come up as one window, tabs in the recorded ordinal order.
    collapseToOrdinalOrder(assign);
    return;
  }

  // ── Rebuild the detached windows ──────────────────────────────────────────
  // Arm the crash guard before we build anything; disarmed by the settle timer.
  s.setValue(QStringLiteral("windowLayout/restoreInProgress"), true);
  s.sync();

  m_loadingLayout = true;
  const QString kDefault = QStringLiteral("__default__");

  QList<DetachedAccountWindow *> wins;
  for (int k = 0; k < geoms.size(); ++k)
    wins.append(createDetachedWindow());

  // Move each account into its saved window (direct, low-level: the normal
  // movers reorder/refresh/save, which we neither need nor want mid-restore).
  for (int i = 0; i < m_accounts.size() && i < assign.size(); ++i) {
    const QString a = assign.at(i);
    if (!a.startsWith(QLatin1Char('d')))
      continue; // stays docked in the main window
    bool ok = false;
    const int k = a.mid(1).toInt(&ok);
    if (!ok || k < 0 || k >= wins.size())
      continue;
    if (m_accounts[i].view)
      wins[k]->stack()->addWidget(m_accounts[i].view); // reparents into it
    m_accounts[i].window = wins[k];
  }

  // Safety against a corrupt/stale save: the main window must keep at least one
  // tab. If everything got assigned away, dock the first account back.
  bool anyDocked = false;
  for (const Account &a : m_accounts)
    if (!a.window) {
      anyDocked = true;
      break;
    }
  if (!anyDocked && !m_accounts.isEmpty()) {
    if (m_accounts[0].view)
      m_accountStack->addWidget(m_accounts[0].view);
    m_accounts[0].window = nullptr;
  }

  // Geometry + active tab for each detached window.
  for (int k = 0; k < wins.size(); ++k) {
    const QStringList p = geoms.value(k).split(QLatin1Char(','));
    if (p.size() == 4)
      wins[k]->setGeometry(p[0].toInt(), p[1].toInt(), p[2].toInt(),
                           p[3].toInt());
    const QString act = actives.value(k);
    const QString actId = (act == kDefault) ? QString() : act;
    const int ai = accountIndexForId(actId);
    if (ai >= 0 && m_accounts[ai].window == wins[k] && m_accounts[ai].view)
      wins[k]->stack()->setCurrentWidget(m_accounts[ai].view);
  }

  // Keep the main window's active tab a docked account.
  const QString mAct = (mainActive == kDefault) ? QString() : mainActive;
  const int mi = accountIndexForId(mAct);
  if (mi >= 0 && !m_accounts[mi].window)
    m_activeAccount = mi;

  // Never show an empty window: drop any detached window a corrupt or stale save
  // left with no accounts.
  for (int k = wins.size() - 1; k >= 0; --k) {
    bool has = false;
    for (const Account &a : m_accounts)
      if (a.window == wins[k]) {
        has = true;
        break;
      }
    if (!has)
      destroyDetachedWindow(wins[k]);
  }

  m_loadingLayout = false;

  // Once the app has run a few seconds without crashing, disarm the guard.
  QTimer::singleShot(4000, this, [this]() {
    SettingsManager::instance().settings().setValue(
        QStringLiteral("windowLayout/restoreInProgress"), false);
  });
}
