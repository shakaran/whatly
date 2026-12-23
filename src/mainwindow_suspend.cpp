// Loading the page of an account when it is needed, and unloading it when idle.
#include "mainwindow.h"

#include "autoreply.h"
#include "common.h"
#include "detachedaccountwindow.h"
#include "performance.h"
#include "webview.h"

#include <QDateTime>
#include <QDebug>
#include <QPointer>
#include <QTimer>
#include <QWebEnginePage>
#include <QWidget>

void MainWindow::nudgeReparentedView(int index) {
#ifdef Q_OS_WIN
  // Windows rebuilds the surface by itself when a view is reparented, so the
  // hide/show below has nothing to repair — it throws away a picture that was
  // already good, and the view then stays black until WhatsApp happens to repaint
  // of its own accord, which is tens of seconds on a quiet chat.
  //
  // Measured rather than reasoned, one binary run both ways with nothing else
  // differing: nudging, an account docked back out of a detached window was black
  // for 35 seconds and one entering grid view for 12; skipping it, neither
  // blacked at all, in the same four paths. Linux is the other way round — there
  // a live view moved between top-levels comes up black and stays black without
  // this — so it is a platform difference, not dead code.
  Q_UNUSED(index);
#else
  if (index < 0 || index >= m_accounts.size())
    return;
  WebView *view = m_accounts[index].view;
  if (!view || m_nudgedViews.contains(view))
    return;
  m_nudgedViews.insert(view);
  // Next turn of the event loop, not now: the window this view has just been put
  // into is still being assembled, and hiding a widget in the middle of its own
  // show event is not something Qt owes us anything for.
  QWidget *raw = view;
  QPointer<WebView> guard(view);
  QTimer::singleShot(0, this, [this, guard, raw]() {
    // Only while it is really on screen — a hide/show on a view that has since
    // been put away would be a flicker for nothing.
    if (guard && guard->isVisible()) {
      guard->hide();
      guard->show();
    }
    // Released only after the show above, whose own Show event comes back
    // through eventFilter() and must find this view still marked.
    m_nudgedViews.remove(raw);
  });
#endif
}

void MainWindow::ensureAccountLoaded(int index) {
  if (index < 0 || index >= m_accounts.size())
    return;
  Account &a = m_accounts[index];
  if (a.loaded || !a.view)
    return;
  // Marked before building, not after. createPageFor() attaches a page to the
  // view, and that can emit a show event, which comes straight back here through
  // eventFilter() — with the flag set afterwards, that would recurse forever.
  a.loaded = true;
  if (a.unloadedWithWindow) {
    // The other half of the line written when it went. Which path got here does
    // not matter — on X11 the view's own show event beats the sweep to it — and
    // the pair is what makes the log readable: a page that came back is not the
    // same event as an account being opened for the first time.
    a.unloadedWithWindow = false;
    qInfo() << "whatly: loading" << a.name << "again — its window is back";
  }
  createPageFor(a.view, a.id);
}

void MainWindow::unloadAccount(int index) {
  if (index < 0 || index >= m_accounts.size())
    return;
  Account &a = m_accounts[index];
  if (!a.loaded || !a.view)
    return;
  QWebEnginePage *page = a.view->page();
  // Cleared before the page goes, so anything reached during teardown sees a
  // dormant account and cannot ask for the page being destroyed.
  a.loaded = false;
  a.ready = false; // nothing loaded on a page that no longer exists
  // Detach first, then delete: the view holds a plain pointer to its page, and
  // deleting it without detaching would leave that pointer dangling for the next
  // caller. Detaching also drops the renderer, which is the memory we are after —
  // freezing the page would have kept every byte of it.
  a.view->setPage(nullptr);
  delete page;
}

void MainWindow::suspendIdleAccounts() {
  const bool enabled = Performance::suspendInactiveAccounts();
  const int threshold = Performance::suspendAfterMinutes() * 60;
  const QDateTime now = QDateTime::currentDateTime();
  for (int i = 0; i < m_accounts.size(); ++i) {
    Account &a = m_accounts[i];
    if (!a.view || !a.loaded)
      continue; // already dormant, nothing left to give back
    const bool isActive = (i == m_activeAccount);
    const bool isVisible = a.view->isVisible(); // grid tiles / detached windows
    const int idle = a.lastActive.isValid()
                         ? int(a.lastActive.secsTo(now))
                         : 0;
    if (Performance::shouldSuspendAccount(enabled, isActive, isVisible, idle,
                                          threshold))
      unloadAccount(i);
  }
  // The same sweep is the safety net for the window rule below: the events catch
  // a window going away while the app is running, and this catches the rest — a
  // window already minimised when the option was switched on, or one the
  // compositor put away without telling us.
  unloadOffscreenWindowAccounts();
}

bool MainWindow::windowIsOffscreen(const QWidget *w) {
  if (!w)
    return false; // an account with no window of its own is nobody's to unload
  return !w->isVisible() || w->isMinimized();
}

QWidget *MainWindow::windowHostingAccount(int idx) const {
  if (idx < 0 || idx >= m_accounts.size())
    return nullptr;
  const Account &a = m_accounts[idx];
  return a.window ? static_cast<QWidget *>(a.window.data())
                  : const_cast<MainWindow *>(this);
}

bool MainWindow::refreshOffscreenSince() {
  const QDateTime now = QDateTime::currentDateTime();
  QHash<const QWidget *, QDateTime> stamps;
  bool wentAway = false;
  for (const QWidget *w : allWindows()) {
    if (!windowIsOffscreen(w))
      continue; // on screen: it has no absence to time
    const QDateTime since = m_offscreenSince.value(w);
    stamps.insert(w, since.isValid() ? since : now);
    if (!since.isValid())
      wentAway = true;
  }
  // Built fresh rather than edited, so a window that came back and one that was
  // closed both drop out without being looked for.
  m_offscreenSince = stamps;
  return wentAway;
}

void MainWindow::unloadOffscreenWindowAccounts() {
  const bool enabled = Performance::suspendInactiveAccounts();
  const bool alsoOffscreen = Performance::unloadOffscreenWindows();
  if (!enabled || !alsoOffscreen) {
    // Rule off: drop the timing state, so re-enabling it later starts the wait
    // from now rather than from a stamp left over from when it was last on —
    // which would unload a still-hidden window's account the instant it is
    // switched back on, against the "wait starts now" contract above. The 60s
    // sweep calls this whatever the settings say, so the clear always lands.
    m_offscreenSince.clear();
    return; // the common case, and the loop below has nothing to say about it
  }
  // Stamped here as well as on the events, so switching the option on while the
  // window is already away starts the wait from now rather than unloading on the
  // spot — and so the sweep can be the whole story on a platform that reports no
  // window state change at all.
  refreshOffscreenSince();
  const int threshold = Performance::suspendAfterMinutes() * 60;
  const QDateTime now = QDateTime::currentDateTime();
  for (int i = 0; i < m_accounts.size(); ++i) {
    if (!m_accounts[i].view || !m_accounts[i].loaded)
      continue; // already dormant
    const QWidget *host = windowHostingAccount(i);
    const QDateTime since = m_offscreenSince.value(host);
    const int away = since.isValid() ? int(since.secsTo(now)) : 0;
    if (Performance::shouldUnloadWithWindow(enabled, alsoOffscreen,
                                            windowIsOffscreen(host), away,
                                            threshold)) {
      // Logged, because from the outside this looks like the account having been
      // thrown away: come back to the window and WhatsApp Web is loading again,
      // with no message and nothing in the interface to say why. One line per
      // account, and only when something really was unloaded.
      qInfo() << "whatly: unloading" << m_accounts[i].name
              << "with the window it was in";
      unloadAccount(i);
      m_accounts[i].unloadedWithWindow = true; // after: unloading clears nothing
    }
  }
}

void MainWindow::reloadOnscreenAccounts() {
  for (int i = 0; i < m_accounts.size(); ++i) {
    const Account &a = m_accounts[i];
    if (!a.view || a.loaded)
      continue;
    // Only what is actually drawn. The other accounts of a window are dormant on
    // purpose — that is the whole feature — and the view's own visibility is what
    // tells them apart, in tab mode and in the grid alike. The window is asked as
    // well because the view's answer is not the same everywhere: minimising on
    // X11 hides the view with the window, and where it does not, the view alone
    // would say a minimised window's account should be built again.
    if (a.view->isVisible() && !windowIsOffscreen(windowHostingAccount(i)))
      ensureAccountLoaded(i); // which does the saying, for either path
  }
}

void MainWindow::noteWindowVisibilityChanged() {
  // Unconditional, and first: a page that was thrown away has to come back
  // however the setting has moved since it went, or turning the option off would
  // leave the window it was on blank until the next tab switch. Deferred by one
  // turn of the event loop because a window coming back is not finished doing so
  // when the event arrives — on a restore from minimised the state is already
  // new, but on a show the children are not visible yet.
  QTimer::singleShot(0, this, [this]() { reloadOnscreenAccounts(); });
  if (!Performance::suspendInactiveAccounts() ||
      !Performance::unloadOffscreenWindows())
    return; // nothing to time
  refreshOffscreenSince();
  armOffscreenTimer();
}

// The single timer, set for the first deadline still to come rather than for a
// fresh full delay (issue #91). There is one timer and a wait per window, so
// arming it for the delay every time any window goes hands it to whichever went
// last: window A hides, then window B hides a minute later, and B's arming moves
// the timer a minute past A's deadline. Reading the earliest of the pending
// waits instead means the timer always belongs to the window that needs it
// soonest, and re-arming after each timeout carries it on to the next one.
//
// Deadlines already passed are left out on purpose. Their windows have just been
// through unloadOffscreenWindowAccounts(), and one that still has a loaded
// account after that is the minute-long sweep's to collect, exactly as before
// — arming for a wait that is already up would fire, find the same window still
// listed, and arm for it again.
void MainWindow::armOffscreenTimer() {
  if (!m_offscreenTimer)
    return;
  // A second past the wait, so a check cannot arrive in the same second the
  // window went and find the wait a hair short.
  const qint64 wait = qint64(Performance::suspendAfterMinutes()) * 60000 + 1000;
  const QDateTime now = QDateTime::currentDateTime();
  qint64 soonest = -1;
  for (auto it = m_offscreenSince.cbegin(); it != m_offscreenSince.cend();
       ++it) {
    if (!it.value().isValid())
      continue;
    const qint64 left = wait - it.value().msecsTo(now);
    if (left <= 0)
      continue; // its wait is up; the unload and the sweep have it
    if (soonest < 0 || left < soonest)
      soonest = left;
  }
  // Nothing left to wait for: every window is back, or every wait is up. Stop
  // rather than leave the last one running: it would fire on a set of windows it
  // was not armed for.
  if (soonest < 0) {
    m_offscreenTimer->stop();
    return;
  }
  m_offscreenTimer->start(int(soonest));
}
