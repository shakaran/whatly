// The grid view of accounts.
#include "mainwindow.h"

#include "accounttabbar.h"
#include "common.h"
#include "detachedaccountwindow.h"
#include "settingsmanager.h"
#include "webview.h"

#include <QLabel>
#include <QPointer>
#include <QScreen>
#include <QSet>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QtMath>

// Tear the grid down, first rescuing the account views (which are owned by the
// app, not by the tiles) so deleting the splitter tree never deletes a view.
void MainWindow::clearGridCells() {
  for (const Account &account : m_accounts)
    if (account.view && m_gridContainer &&
        m_gridContainer->isAncestorOf(account.view)) {
      account.view->setParent(nullptr);
      account.view->setMinimumSize(0, 0); // drop the grid-only minimum
    }
  m_gridRowSplits.clear();
  if (m_gridVSplit) {
    delete m_gridVSplit; // deletes the row splitters + tile wrappers + captions
    m_gridVSplit = nullptr;
  }
  if (m_gridContainer)
    m_gridContainer->setMinimumSize(0, 0);
  m_gridMinSize = QSize(); // stop syncGridContainerSize sizing a torn-down grid
  m_gridLabels.clear();
}

// The minimum size of one grid tile. Like the window minimum
// (applyMinimumSize), it follows a zoomed-out page down, so zooming out fits
// more accounts on screen instead of pinning every tile at full size.
QSize MainWindow::gridTileMinSize() const {
  const double zoom = SettingsManager::instance()
                          .settings()
                          .value("zoomFactor", 1.0)
                          .toDouble();
  const double factor = qBound(0.5, zoom, 1.0);
  return QSize(static_cast<int>(kGridMinWidth * factor),
               static_cast<int>(kGridMinHeight * factor));
}

// Build the grid as a vertical splitter of rows, each a horizontal splitter of
// tiles (caption + account view). Dragging a divider resizes a row or column;
// column widths are mirrored across rows so a column stays uniform. Every view
// keeps the WebApp's usable minimum, so the scroll area scrolls rather than
// hiding a tile when the window is too small.
void MainWindow::relayoutGrid() {
  if (!m_gridContainer)
    return;
  clearGridCells();

  const int n = m_accounts.size();
  if (n == 0)
    return;

  const int cols = qMax(1, static_cast<int>(qCeil(qSqrt(qreal(n)))));
  const int rows = (n + cols - 1) / cols;
  const QSize tileMin = gridTileMinSize();

  m_gridVSplit = new QSplitter(Qt::Vertical, m_gridContainer);
  m_gridVSplit->setChildrenCollapsible(false);
  m_gridVSplit->setHandleWidth(kGridHandle);
  m_gridContainer->layout()->addWidget(m_gridVSplit);

  int idx = 0;
  for (int r = 0; r < rows; ++r) {
    auto *rowSplit = new QSplitter(Qt::Horizontal, m_gridVSplit);
    rowSplit->setChildrenCollapsible(false);
    rowSplit->setHandleWidth(kGridHandle);
    for (int c = 0; c < cols && idx < n; ++c, ++idx) {
      WebView *view = m_accounts[idx].view;
      if (!view) {
        m_gridLabels.append(QPointer<QLabel>(nullptr));
        continue;
      }
      // Each tile is a caption (account name + unread) above its account view,
      // so it is obvious which tile is which.
      auto *cell = new QWidget;
      auto *box = new QVBoxLayout(cell);
      box->setContentsMargins(0, 0, 0, 0);
      box->setSpacing(0);
      auto *caption = new QLabel(cell);
      caption->setObjectName(QStringLiteral("gridCellCaption"));
      caption->setAlignment(Qt::AlignCenter);
      caption->setContentsMargins(4, 2, 4, 2);
      view->setAccessibleName(m_accounts[idx].name);
      view->setMinimumSize(tileMin);
      box->addWidget(caption);
      box->addWidget(view, 1); // reparents the view into the tile, from anywhere
      m_gridLabels.append(caption);
      rowSplit->addWidget(cell);
      view->show();
    }
    m_gridVSplit->addWidget(rowSplit);
    m_gridRowSplits.append(rowSplit);
    // Dragging a column divider in one row mirrors to the others and counts as
    // a user customization.
    connect(rowSplit, &QSplitter::splitterMoved, this,
            [this, rowSplit](int, int) {
              if (m_gridSyncing)
                return;
              syncGridColumns(rowSplit);
              markGridCustomized();
            });
  }
  // Dragging a row divider counts as a user customization.
  connect(m_gridVSplit, &QSplitter::splitterMoved, this, [this](int, int) {
    if (m_gridSyncing)
      return;
    markGridCustomized();
  });

  // The whole grid at minimum tile size. syncGridContainerSize keeps the
  // container at least this big, so the scroll area shows a single full-grid
  // scrollbar when the window is too small — instead of shrinking each tile
  // until it grows its own scrollbar.
  const int captionH = 24;
  m_gridMinSize =
      QSize(cols * tileMin.width() + (cols - 1) * kGridHandle,
            rows * (tileMin.height() + captionH) + (rows - 1) * kGridHandle);
  syncGridContainerSize();
  updateGridCaptions();
}

// Keep the grid container at max(viewport, whole-grid-minimum) so the scroll
// area (not the tiles) owns the scrollbars.
void MainWindow::syncGridContainerSize() {
  if (!m_gridContainer || !m_gridScroll || m_gridMinSize.isEmpty())
    return;
  const QSize vp = m_gridScroll->viewport()->size();
  m_gridContainer->resize(qMax(vp.width(), m_gridMinSize.width()),
                          qMax(vp.height(), m_gridMinSize.height()));
}

// Mirror one row's column widths onto every other row, so a column resize is
// uniform across the grid.
void MainWindow::syncGridColumns(QSplitter *source) {
  if (!source)
    return;
  const QList<int> sizes = source->sizes();
  m_gridSyncing = true;
  for (QSplitter *rs : m_gridRowSplits)
    if (rs && rs != source && rs->count() == sizes.size())
      rs->setSizes(sizes);
  m_gridSyncing = false;
}

// Snapshot the current dividers and grid window size, so a customized layout can
// be reapplied on re-entry and (when opted in) persisted across restarts.
void MainWindow::captureGridSizes() {
  if (m_gridVSplit)
    m_gridSavedRows = m_gridVSplit->sizes();
  if (!m_gridRowSplits.isEmpty() && m_gridRowSplits.first())
    m_gridSavedCols = m_gridRowSplits.first()->sizes();
  if (!isMaximized() && !isFullScreen())
    m_gridSavedGeom = geometry();
}

// The user dragged a divider (or resized the grid window): remember it.
void MainWindow::markGridCustomized() {
  if (m_gridResizing || m_viewMode != ViewMode::Grid)
    return;
  m_gridCustomized = true;
  captureGridSizes();
  saveWindowLayout();
}

// Grow the window so a grid of every account fits at the WebApp's usable
// minimum, capped to the screen (the scroll area covers any shortfall).
void MainWindow::growWindowForGrid() {
  if (isMaximized() || isFullScreen())
    return; // already plenty of room, or cannot resize — the scroll area copes
  const int n = qMax(1, m_accounts.size());
  const int cols = qMax(1, static_cast<int>(qCeil(qSqrt(qreal(n)))));
  const int rows = (n + cols - 1) / cols;
  const int captionH = 24;
  const QSize tileMin = gridTileMinSize();
  // Ask for the whole grid at minimum PLUS some slack. Growing to exactly the
  // minimum leaves every tile pinned at its floor, so a divider cannot give one
  // tile room without taking it from a neighbour that has none to give — the
  // dividers look broken until the window is enlarged by hand.
  const int needW =
      cols * tileMin.width() + (cols - 1) * kGridHandle + kGridSlack;
  const int needH = rows * (tileMin.height() + captionH) +
                    (rows - 1) * kGridHandle + kGridSlack;
  // Grow the WINDOW by however much more the display area needs, so window
  // chrome (title bar, margins) is accounted for automatically.
  const QSize cur = m_displayStack ? m_displayStack->size() : size();
  int targetW = width() + qMax(0, needW - cur.width());
  int targetH = height() + qMax(0, needH - cur.height());
  int nx = x(), ny = y();
  if (QScreen *scr = screen()) {
    const QRect avail = scr->availableGeometry();
    targetW = qMin(targetW, avail.width());
    targetH = qMin(targetH, avail.height());
    // Growing can push the window past the screen edge — slide it back so the
    // whole (now larger) window is visible.
    if (nx + targetW > avail.right())
      nx = avail.right() - targetW;
    if (ny + targetH > avail.bottom())
      ny = avail.bottom() - targetH;
    nx = qMax(nx, avail.left());
    ny = qMax(ny, avail.top());
  }
  m_gridResizing = true;
  resize(targetW, targetH);
  move(nx, ny);
  QTimer::singleShot(0, this, [this]() { m_gridResizing = false; });
}

// Distribute the rows and columns equally and grow the window to fit; clears the
// "customized" flag so nothing is remembered until the user drags again.
void MainWindow::resetGridTiles() {
  if (m_viewMode != ViewMode::Grid)
    return;
  m_gridCustomized = false;
  growWindowForGrid();
  m_gridSyncing = true;
  if (m_gridVSplit)
    m_gridVSplit->setSizes(QList<int>(m_gridVSplit->count(), 1 << 16));
  for (QSplitter *rs : m_gridRowSplits)
    if (rs)
      rs->setSizes(QList<int>(rs->count(), 1 << 16));
  m_gridSyncing = false;
  saveWindowLayout(); // persists gridCustomized = false
}

// Reapply a remembered custom layout (dividers + window size). If the saved
// shape no longer matches the current tile count, fall back to a clean reset.
void MainWindow::applyGridSizes() {
  const int rows = m_gridVSplit ? m_gridVSplit->count() : 0;
  const int cols = (!m_gridRowSplits.isEmpty() && m_gridRowSplits.first())
                       ? m_gridRowSplits.first()->count()
                       : 0;
  if (rows == 0 || m_gridSavedRows.size() != rows ||
      m_gridSavedCols.size() != cols) {
    resetGridTiles();
    return;
  }
  if (m_gridSavedGeom.isValid() && !isMaximized() && !isFullScreen()) {
    m_gridResizing = true;
    setGeometry(m_gridSavedGeom);
    QTimer::singleShot(0, this, [this]() { m_gridResizing = false; });
  }
  m_gridSyncing = true;
  m_gridVSplit->setSizes(m_gridSavedRows);
  for (QSplitter *rs : m_gridRowSplits)
    if (rs)
      rs->setSizes(m_gridSavedCols);
  m_gridSyncing = false;
}

// Keep each tile's caption in step with the account name and unread count.
void MainWindow::updateGridCaptions() {
  for (int i = 0; i < m_gridLabels.size() && i < m_accounts.size(); ++i) {
    QLabel *label = m_gridLabels.at(i);
    if (!label)
      continue;
    const Account &account = m_accounts[i];
    label->setText(account.unread > 0
                       ? tr("%1 — %2 unread").arg(account.name).arg(account.unread)
                       : account.name);
  }
}

void MainWindow::setViewMode(ViewMode mode) {
  m_viewMode = mode;
  SettingsManager::instance().settings().setValue(
      "viewMode", static_cast<int>(mode));

  QSet<DetachedAccountWindow *> wins;
  for (const Account &a : m_accounts)
    if (a.window)
      wins.insert(a.window);

  if (mode == ViewMode::Grid) {
    // Remember the tabbed size to restore when Grid is left.
    if (!isMaximized() && !isFullScreen())
      m_preGridGeometry = geometry();
    // Collapse everything: hide the strip and the detached windows, and pull
    // every account's view into the tiles.
    m_accountBar->hide();
    for (DetachedAccountWindow *w : wins)
      w->hide();
    relayoutGrid(); // build the splitter tree, reparenting views into tiles
    m_displayStack->setCurrentWidget(m_gridScroll);
    // Reapply the user's remembered layout, or lay the tiles out equally and
    // grow the window so each is at least the WebApp's usable minimum.
    if (m_gridCustomized)
      applyGridSizes();
    else
      resetGridTiles();
  } else {
    // Restore: rescue the views out of the tiles, hand each back to the window
    // it belongs to, then show the strips and the detached windows again.
    clearGridCells();
    for (int i = 0; i < m_accounts.size(); ++i) {
      WebView *view = m_accounts[i].view;
      if (!view)
        continue;
      if (m_accounts[i].window)
        m_accounts[i].window->stack()->addWidget(view);
      else
        m_accountStack->addWidget(view);
    }
    for (DetachedAccountWindow *w : wins)
      w->show();
    m_displayStack->setCurrentWidget(m_accountStack);
    refreshAccountTabs(); // rebuild main + detached strips; sets strip visibility
    setActiveAccount(m_activeAccount);
    // Return to the size the window had before Grid grew it.
    if (m_preGridGeometry.isValid()) {
      setGeometry(m_preGridGeometry);
      m_preGridGeometry = QRect();
    }
  }

  if (m_viewTabsAction)
    m_viewTabsAction->setChecked(mode == ViewMode::Tabs);
  if (m_viewGridAction)
    m_viewGridAction->setChecked(mode == ViewMode::Grid);
}
