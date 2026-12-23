// The window itself: geometry, zoom, and bringing the windows of the app forward.
#include "mainwindow.h"

#include "common.h"
#include "detachedaccountwindow.h"
#include "mprisplayer.h"
#include "settingsmanager.h"
#include "translator.h"
#include "utils.h"

#include <QDateTime>
#include <QEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QTimer>
#include <QWidget>

#include <algorithm>

// ── Window geometry ───────────────────────────────────────────────────────────

// Qt's saveGeometry() is not usable while the window is maximized: on Wayland
// normalGeometry() then reports the *maximized* rectangle, so the blob records
// "maximized, and the size to restore down to is the maximized size". Restoring
// that on the next run left the window maximized from the very first frame,
// having never been in a normal state, so the compositor — which decides the
// restore-down size on Wayland — had nothing to go back to and the button did
// nothing. Track the normal geometry ourselves instead, and on startup show the
// window normal first and maximize afterwards, so the compositor learns the
// size to restore to. (Reproduced with a bare QMainWindow: it is a Qt/Wayland
// behaviour, not something this app causes.)
void MainWindow::trackNormalGeometry() {
  if (!isVisible() || isMaximized() || isFullScreen() || isMinimized())
    return;

  // On Wayland the resize to the maximized size arrives *before* the maximized
  // flag flips, so right now the window can look like a normal window that
  // happens to be screen-sized — and recording that would store the maximized
  // rectangle as the normal one, the very corruption this exists to avoid. Let
  // the geometry settle and check the state again before believing it.
  if (!m_normalGeometryTimer) {
    m_normalGeometryTimer = new QTimer(this);
    m_normalGeometryTimer->setSingleShot(true);
    m_normalGeometryTimer->setInterval(250);
    connect(m_normalGeometryTimer, &QTimer::timeout, this, [this]() {
      if (isVisible() && !isMaximized() && !isFullScreen() && !isMinimized())
        m_normalGeometry = geometry();
    });
  }
  m_normalGeometryTimer->start();
}

void MainWindow::saveWindowGeometry() {
  QSettings &settings = SettingsManager::instance().settings();
  const bool maximized = isMaximized() || isFullScreen();

  // Last line of defence: never persist the maximized rectangle as the normal
  // geometry. If it slipped through anyway, keep whatever was stored before
  // rather than write a value that leaves restore-down with nowhere to go.
  const bool looksLikeTheMaximizedRect = maximized && m_normalGeometry == geometry();
  if (m_normalGeometry.isValid() && !looksLikeTheMaximizedRect)
    settings.setValue("normalGeometry", m_normalGeometry);

  settings.setValue("wasMaximized", maximized);
}

void MainWindow::restoreMainWindow() {
  QSettings &settings = SettingsManager::instance().settings();

  const QRect normalGeometry = settings.value("normalGeometry").toRect();
  if (normalGeometry.isValid()) {
    m_normalGeometry = normalGeometry;
    setGeometry(normalGeometry);
    // Applied once the window is on screen, not here: it has to be mapped in
    // its normal state first for the restore-down size to be remembered.
    m_restoreMaximized = settings.value("wasMaximized", false).toBool();
    return;
  }

  // Installs that predate the keys above still have Qt's blob.
  if (settings.value("geometry").isValid()) {
    restoreGeometry(settings.value("geometry").toByteArray());

    if (isMaximized() || isFullScreen()) {
      // A blob saved while maximized carries the maximized rectangle as its
      // normal geometry, so there is no previous size left in it to recover.
      // Come up normal at the default size and maximize after mapping: without
      // this the window would stay stuck maximized, and — never having been in
      // a normal state — would never record a normal geometry to save either,
      // so it could not heal on its own.
      setWindowState(windowState() &
                     ~(Qt::WindowMaximized | Qt::WindowFullScreen));
      resize(800, 684);
      m_restoreMaximized = true;
    }

    if (!m_restoreMaximized) {
      QPoint pos = QCursor::pos();
      for (auto screen : QGuiApplication::screens()) {
        QRect screenRect = screen->geometry();
        if (screenRect.contains(pos)) {
          move(screenRect.center() - rect().center());
        }
      }
    }
    m_normalGeometry = geometry();
  } else {
    resize(800, 684);
  }
}

void MainWindow::showEvent(QShowEvent *event) {
  QMainWindow::showEvent(event);

  // Refresh the tray menu here as well as from its aboutToShow signal: a menu
  // the desktop shell renders itself may never emit that, leaving the entries
  // stale (see checkWindowState).
  checkWindowState();
  // Back from the tray: whatever was unloaded with this window is built again.
  noteWindowVisibilityChanged();

  if (m_geometryRestored)
    return;
  m_geometryRestored = true;
  if (!m_restoreMaximized)
    return;
  // Queued, so the window is actually mapped at its normal size before the
  // compositor is asked to maximize it.
  QTimer::singleShot(0, this, [this]() { showMaximized(); });
}

void MainWindow::hideEvent(QHideEvent *event) {
  QMainWindow::hideEvent(event);
  checkWindowState();
  noteWindowVisibilityChanged(); // put away to the tray: start the clock on it
}

void MainWindow::resizeEvent(QResizeEvent *event) {
  QMainWindow::resizeEvent(event);
  trackNormalGeometry();
  // A user resize while the grid is showing counts as a customization (ours are
  // flagged via m_gridResizing so they don't).
  if (m_viewMode == ViewMode::Grid && !m_gridResizing &&
      event->oldSize().isValid() && event->size() != event->oldSize())
    markGridCustomized();
  if (!m_lockWidget || event->size() == event->oldSize())
    return;
  // Track the central widget it now lives in, not the whole window.
  m_lockWidget->resize(centralWidget() ? centralWidget()->size() : size());
}

void MainWindow::moveEvent(QMoveEvent *event) {
  QMainWindow::moveEvent(event);
  trackNormalGeometry();
}

// ── Window state & zoom ───────────────────────────────────────────────────────

void MainWindow::changeEvent(QEvent *e) {
  if (e->type() == QEvent::WindowStateChange) {
    handleZoomOnWindowStateChange(static_cast<QWindowStateChangeEvent *>(e));
    // Minimised or restored: both directions land here, and the handler works out
    // which it was from the state the window is in now. A hide has its own event
    // — Qt does not call minimising a state change of visibility.
    noteWindowVisibilityChanged();
  }
  // Remember when the window last lost activation: a tray-icon click moves
  // focus to the shell before iconActivated() runs, so this lets it tell "was
  // frontmost a moment ago" apart from "buried under another window".
  if (e->type() == QEvent::ActivationChange && !isActiveWindow())
    m_lastDeactivationMs = QDateTime::currentMSecsSinceEpoch();
  // Track focus order: the main window becoming active makes it "main" (front).
  if (e->type() == QEvent::ActivationChange && isActiveWindow())
    noteWindowFocused(nullptr);
  QMainWindow::changeEvent(e);
}

void MainWindow::handleZoomOnWindowStateChange(
    const QWindowStateChangeEvent *ev) {
  if (m_settingsWidget == nullptr)
    return;
  if (ev->oldState().testFlag(Qt::WindowMaximized) &&
      windowState().testFlag(Qt::WindowNoState)) {
    emit m_settingsWidget->zoomChanged();
  } else if ((!ev->oldState().testFlag(Qt::WindowMaximized) &&
              windowState().testFlag(Qt::WindowMaximized)) ||
             (!ev->oldState().testFlag(Qt::WindowMaximized) &&
              windowState().testFlag(Qt::WindowFullScreen))) {
    emit m_settingsWidget->zoomMaximizedChanged();
  }
}

// The minimum window size follows the normal zoom factor. At a zoom below 1 the
// content is smaller, so the window should be allowed to shrink with it —
// otherwise a user who zooms out to tuck the window into a corner cannot resize
// it down to match, which is the whole point of zooming out. A zoom above 1 does
// not force a larger minimum: WhatsApp Web reflows, so the base size still fits.
void MainWindow::applyMinimumSize() {
  const double zoom = SettingsManager::instance()
                          .settings()
                          .value("zoomFactor", 1.0)
                          .toDouble();
  const double factor = std::clamp(zoom, 0.5, 1.0);
  int minW = static_cast<int>(kBaseMinWidth * factor);
  int minH = static_cast<int>(kBaseMinHeight * factor);
  // On a small display — a Linux phone such as the PinePhone in portrait, or any
  // cramped screen — the base minimum can be wider or taller than the screen
  // itself, which pins the window larger than it can fit and clips the UI. Never
  // demand more than the available screen area (issue #239).
  if (QScreen *scr = screen()) {
    const QSize avail = scr->availableSize();
    minW = std::min(minW, avail.width());
    minH = std::min(minH, avail.height());
  }
  setMinimumWidth(minW);
  setMinimumHeight(minH);
}

void MainWindow::handleZoom() {
  if (windowState().testFlag(Qt::WindowMaximized) ||
      windowState().testFlag(Qt::WindowFullScreen)) {
    double currentFactor =
        SettingsManager::instance()
            .settings()
            .value("zoomFactorMaximized", defaultZoomFactorMaximized)
            .toDouble();
    m_webEngine->page()->setZoomFactor(currentFactor);
  } else if (windowState().testFlag(Qt::WindowNoState)) {
    double currentFactor = SettingsManager::instance()
                               .settings()
                               .value("zoomFactor", 1.0)
                               .toDouble();
    m_webEngine->page()->setZoomFactor(currentFactor);
    applyMinimumSize();   // let the window shrink to match a zoomed-out page
  }
}

// Ctrl +/-/0 zoom. The page keeps two zoom levels (normal and maximized), so
// nudge whichever one is in effect, persist it, and re-apply.
void MainWindow::zoomBy(double delta) {
  const bool maximized = windowState().testFlag(Qt::WindowMaximized) ||
                         windowState().testFlag(Qt::WindowFullScreen);
  const QString key = maximized ? QStringLiteral("zoomFactorMaximized")
                                : QStringLiteral("zoomFactor");
  const double def = maximized ? defaultZoomFactorMaximized : 1.0;
  QSettings &s = SettingsManager::instance().settings();
  const double next = clampZoom(s.value(key, def).toDouble() + delta);
  s.setValue(key, next);
  m_webEngine->page()->setZoomFactor(next);
  applyMinimumSize();
}

void MainWindow::zoomIn() { zoomBy(0.1); }
void MainWindow::zoomOut() { zoomBy(-0.1); }

// Reset the in-effect zoom (normal or maximized) back to 1:1.
void MainWindow::zoomReset() {
  // In grid view, Ctrl+0 redistributes the tiles equally instead of zooming.
  if (m_viewMode == ViewMode::Grid) {
    resetGridTiles();
    return;
  }
  const bool maximized = windowState().testFlag(Qt::WindowMaximized) ||
                         windowState().testFlag(Qt::WindowFullScreen);
  const QString key = maximized ? QStringLiteral("zoomFactorMaximized")
                                : QStringLiteral("zoomFactor");
  SettingsManager::instance().settings().setValue(
      key, maximized ? defaultZoomFactorMaximized : 1.0);
  handleZoom();
}

QWidget *MainWindow::frontWindow() const {
  // m_focusOrder is most-recently-focused first, with a null entry standing for
  // this window. Both this window and every detached one record their own
  // activation, so the front entry is the last window the user touched.
  DetachedAccountWindow *front =
      m_focusOrder.isEmpty() ? nullptr : m_focusOrder.first();
  return front ? static_cast<QWidget *>(front)
               : static_cast<QWidget *>(const_cast<MainWindow *>(this));
}

QList<QWidget *> MainWindow::allWindows() const {
  QList<QWidget *> out;
  out << const_cast<MainWindow *>(this);
  for (const Account &a : m_accounts)
    if (a.window && !out.contains(a.window))
      out << a.window;
  return out;
}

QList<QWidget *> MainWindow::windowsByFocus() const {
  // m_focusOrder is most-recently-focused first, with a null entry standing for
  // this window (see frontWindow()). Translate that, then let the pure helper do
  // the ordering — it is the part with the rules in it (repeats, windows since
  // closed, windows never focused) and the part worth testing.
  QList<QWidget *> history;
  for (DetachedAccountWindow *win : m_focusOrder)
    history << (win ? static_cast<QWidget *>(win)
                    : static_cast<QWidget *>(const_cast<MainWindow *>(this)));
  return Utils::orderedByHistory(history, allWindows());
}

void MainWindow::hideAllWindows() {
  for (QWidget *w : allWindows())
    w->hide();
}

void MainWindow::toggleBossHide() {
  bool anyVisible = false;
  for (QWidget *w : allWindows())
    if (w->isVisible()) {
      anyVisible = true;
      break;
    }
  if (anyVisible) {
    // Hide everything and stop message popups until the windows come back, so a
    // toast cannot surface right after the panic hide.
    m_bossHidden = true;
    if (m_webEngine && m_webEngine->page())
      m_webEngine->page()->runJavaScript(MprisPlayer::pauseAllScript());
    hideAllWindows();
  } else {
    restoreAllWindows(); // clears m_bossHidden, re-enabling popups
  }
}

void MainWindow::restoreAllWindows() {
  m_bossHidden = false; // any way back in re-enables message popups
  // Least-recently-used first, so what comes back is stacked the way it was
  // left, and the window the user was actually in ends up on top.
  const QList<QWidget *> order = windowsByFocus();
  for (int i = order.size() - 1; i > 0; --i) {
    QWidget *w = order[i];
    w->setWindowState(w->windowState() & ~Qt::WindowMinimized);
    w->show();
    w->raise();
  }
  bringForward(order.isEmpty() ? this : order.first());
}

void MainWindow::bringForward(QWidget *w) {
  if (!w)
    return;
  w->setWindowState((w->windowState() & ~Qt::WindowMinimized) |
                    Qt::WindowActive);
  w->show();
  w->raise();
  w->activateWindow();
}

void MainWindow::raiseWindow() { bringForward(frontWindow()); }

// ── Fullscreen ────────────────────────────────────────────────────────────────

void MainWindow::fullScreenRequested(QWebEngineFullScreenRequest request) {
  if (request.toggleOn()) {
    windowStateBeforeFullScreen = this->windowState();
    this->hide();
    m_webEngine->showFullScreen();
    m_webEngine->setWindowState(Qt::WindowFullScreen);
    this->setWindowState(Qt::WindowFullScreen);
    this->show();
  } else {
    this->hide();
    m_webEngine->showNormal();
    this->setWindowState(windowStateBeforeFullScreen);
    this->show();
  }
  request.accept();
}
