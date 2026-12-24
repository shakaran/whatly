// Counting unread chats, and showing the count in the tray and the launcher.
#include "mainwindow.h"
#include "portable.h"

#include "appprofile.h"
#include "chatnav.h"
#include "common.h"
#include "detachedaccountwindow.h"
#include "settingsmanager.h"
#include "webview.h"

#include <QAction>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QWebEnginePage>
#include <QWidget>

#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusMessage>
#include <QVariantMap>
#endif

// The file `whatly --unread` reads: the current unread total for this account.
// Kept in the runtime dir (cleared on logout) with the profile suffix, so each
// --profile account has its own.
static QString unreadCountFile() {
  QString dir =
      Portable::location(QStandardPaths::RuntimeLocation);
  if (dir.isEmpty())
    dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
  return dir + QStringLiteral("/whatly-unread") + AppProfile::suffix();
}

bool MainWindow::alwaysShowAccountTabs() {
  return SettingsManager::instance()
      .settings()
      .value(QStringLiteral("alwaysShowAccountTabs"), false)
      .toBool();
}

void MainWindow::setAlwaysShowAccountTabs(bool enabled) {
  SettingsManager::instance().settings().setValue(
      QStringLiteral("alwaysShowAccountTabs"), enabled);
}

bool MainWindow::unreadCountIncludesMuted() {
  return SettingsManager::instance()
      .settings()
      .value(QStringLiteral("unreadCountIncludesMuted"), true)
      .toBool();
}

void MainWindow::setUnreadCountIncludesMuted(bool enabled) {
  SettingsManager::instance().settings().setValue(
      QStringLiteral("unreadCountIncludesMuted"), enabled);
}

bool MainWindow::unreadCountIncludesArchived() {
  return SettingsManager::instance()
      .settings()
      .value(QStringLiteral("unreadCountIncludesArchived"), false)
      .toBool();
}

void MainWindow::setUnreadCountIncludesArchived(bool enabled) {
  SettingsManager::instance().settings().setValue(
      QStringLiteral("unreadCountIncludesArchived"), enabled);
}

bool MainWindow::unreadCountCountsMessages() {
  return SettingsManager::instance()
      .settings()
      .value(QStringLiteral("unreadCountCountsMessages"), false)
      .toBool();
}

void MainWindow::setUnreadCountCountsMessages(bool enabled) {
  SettingsManager::instance().settings().setValue(
      QStringLiteral("unreadCountCountsMessages"), enabled);
}

void MainWindow::countUnread(int idx) {
  if (idx < 0 || idx >= m_accounts.size())
    return;
  QWebEnginePage *page = pageOf(m_accounts[idx]);
  if (!page)
    return; // dormant: it has nothing to count with
  const QString id = m_accounts[idx].id;
  page->runJavaScript(
      ChatNav::unreadSummaryScript(unreadCountIncludesMuted(),
                                   unreadCountIncludesArchived()),
      [this, id](const QVariant &result) {
        const int i = accountIndexForId(id);
        if (i < 0)
          return;
        // A count that could not be taken must leave the badge as it is. Zero is
        // an answer — nothing is unread — and it has to be told apart from a
        // page that was reloading, a store that would not open and a script that
        // returned something unexpected, or the badge clears itself every time
        // one of those happens, which during a reload is every time.
        QJsonParseError parse{};
        const QJsonDocument doc =
            QJsonDocument::fromJson(result.toString().toUtf8(), &parse);
        if (parse.error != QJsonParseError::NoError || !doc.isObject())
          return;
        const QJsonObject o = doc.object();
        const QJsonValue counted = o.value(QStringLiteral("chats"));
        if (o.value(QStringLiteral("source")).toString() ==
                QLatin1String("none") ||
            !counted.isDouble() || counted.toInt() < 0)
          return;
        const int chats = counted.toInt();
        const int messages = o.value(QStringLiteral("messages")).toInt();
        const int shown = unreadCountCountsMessages() ? messages : chats;

        // The detail behind the badge, for the tray tooltip. The muted split comes
        // from the database walk only; the fallback that counts drawn rows cannot
        // see it, and its absence must not read as "none are muted".
        UnreadBreakdown detail;
        detail.chats = chats;
        detail.messages = messages;
        detail.mutedKnown = o.contains(QStringLiteral("mutedChats"));
        detail.mutedChats = o.value(QStringLiteral("mutedChats")).toInt();
        detail.mutedMessages = o.value(QStringLiteral("mutedMessages")).toInt();
        // Whether chats/messages already count the muted ones, so the tooltip can
        // add them back for the real total when the badge is set to leave them out.
        detail.mutedInTotal = unreadCountIncludesMuted();
        const bool detailMoved =
            m_accounts[i].unreadDetail.messages != detail.messages ||
            m_accounts[i].unreadDetail.chats != detail.chats ||
            m_accounts[i].unreadDetail.mutedChats != detail.mutedChats ||
            m_accounts[i].unreadDetail.mutedMessages != detail.mutedMessages;
        m_accounts[i].unreadDetail = detail;

        if (m_accounts[i].unread == shown) {
          // The badge is unchanged, but the tooltip's detail may not be: unread
          // messages arriving in muted chats move nothing else.
          if (detailMoved)
            updateTrayUnread();
          return;
        }
        m_accounts[i].unread = shown;
        refreshAccountTabs();
        updateTrayUnread();
      });
}

void MainWindow::countUnreadEverywhere() {
  for (int i = 0; i < m_accounts.size(); ++i)
    countUnread(i);
}

// Every account that has a page, and the last answer is kept for the ones that
// do not. An account with no page is exactly the account you need a way back
// into: its window may be behind everything or put away, and dropping its chats
// from this menu removes the one handle that would have brought it back. The
// entries go stale, which is the honest state of a list nobody is reading — a
// week-old chat name still opens the right conversation, and opening it is the
// point.
//
// Driven by every title change, and WhatsApp changes the title whenever a message
// arrives anywhere, so the scan itself is rate-limited; the menu is rebuilt from
// what is already known every time.
void MainWindow::refreshRecentUnread() {
  if (!m_recentUnreadMenu)
    return;
  if (!m_recentUnreadScan.isValid() || m_recentUnreadScan.elapsed() > 3000) {
    m_recentUnreadScan.restart();
    for (const Account &account : m_accounts) {
      QWebEnginePage *page = pageOf(account);
      if (!page)
        continue; // dormant: keep whatever it last reported
      const QString accountId = account.id;
      page->runJavaScript(
          ChatNav::unreadChatsScript(6),
          [this, accountId](const QVariant &result) {
            const int idx = accountIndexForId(accountId);
            if (idx < 0)
              return;
            QList<QPair<QString, int>> found;
            const QJsonArray arr =
                QJsonDocument::fromJson(result.toString().toUtf8()).array();
            for (const QJsonValue &v : arr) {
              const QString name =
                  v.toObject().value(QStringLiteral("name")).toString();
              if (name.isEmpty())
                continue;
              found << qMakePair(
                  name, v.toObject().value(QStringLiteral("count")).toInt());
            }
            m_accounts[idx].recentUnread = found;
            rebuildRecentUnreadMenu();
          });
    }
  }
  rebuildRecentUnreadMenu();
}

// Entries are REUSED rather than cleared and rebuilt. Picking one switches
// account, which reaches the tray unread count, which comes back here — and
// deleting the action whose signal is still being delivered is a crash, not an
// inefficiency. So the pool only grows, spare entries are hidden, and what each
// entry points at is remembered beside it.
void MainWindow::rebuildRecentUnreadMenu() {
  if (!m_recentUnreadMenu)
    return;
  // Which account each chat belongs to is only worth saying when more than one
  // account has anything to show.
  int contributing = 0;
  for (const Account &account : m_accounts)
    if (!account.recentUnread.isEmpty())
      ++contributing;

  QList<QAction *> entries = m_recentUnreadMenu->actions();
  m_recentUnreadTargets.clear();
  QStringList labels;
  for (const Account &account : m_accounts) {
    for (const QPair<QString, int> &chat : account.recentUnread) {
      QString label = chat.first;
      if (label.size() > 32)
        label = label.left(31) + QChar(0x2026);
      label = QStringLiteral("%1  (%2)").arg(label).arg(chat.second);
      if (contributing > 1)
        label = account.name + QStringLiteral(" · ") + label;
      labels << label;
      m_recentUnreadTargets << qMakePair(account.id, chat.first);
    }
  }

  while (entries.size() < labels.size()) {
    const int slot = entries.size();
    QAction *entry = m_recentUnreadMenu->addAction(QString());
    connect(entry, &QAction::triggered, this, [this, slot]() {
      if (slot < m_recentUnreadTargets.size())
        openChatByName(m_recentUnreadTargets[slot].first,
                       m_recentUnreadTargets[slot].second);
    });
    entries << entry;
  }
  for (int i = 0; i < entries.size(); ++i) {
    entries[i]->setVisible(i < labels.size());
    if (i < labels.size())
      entries[i]->setText(labels[i]);
  }
  m_recentUnreadMenu->menuAction()->setVisible(!labels.isEmpty());
}

void MainWindow::openChatByName(const QString &accountId, const QString &name,
                                const QString &chatId) {
  const int idx = accountIndexForId(accountId);
  if (idx < 0)
    return;
  // A tray pick is a request to use Whatly, so a window has to come up — the one
  // that actually holds this account. Raising this one and then switching a chat
  // in a window the user cannot see is worse than doing nothing.
  QWidget *host = m_accounts[idx].window
                      ? static_cast<QWidget *>(m_accounts[idx].window)
                      : static_cast<QWidget *>(this);
  // bringForward() is #55's, and it is the same four calls with the ordering
  // that survives a hidden window; using it here keeps one way of raising a
  // window in the app rather than two that can drift apart.
  bringForward(host);
  // A detached account is already the one its own window shows, so this is a
  // no-op there and a tab switch here.
  setActiveAccount(idx);
  // And it may have had no page at all until a moment ago.
  ensureAccountLoaded(idx);
  QWebEnginePage *page = pageOf(m_accounts[idx]);
  if (!page)
    return;
  // A page built for this pick has not loaded WhatsApp yet, so the chat it is
  // being asked for does not exist on it. Remember the request and run it when
  // the page reports itself loaded; only one is ever pending, because a second
  // pick replaces what the user asked for.
  if (!m_accounts[idx].ready) {
    m_pendingChatAccount = accountId;
    m_pendingChatName = name;
    return;
  }
  page->runJavaScript(ChatNav::openChatByNameScript(name, chatId));
}

void MainWindow::updateTrayUnread() {
  refreshRecentUnread(); // keep the tray's recent-unread submenu in step (#3)
  int total = 0;
  for (const Account &a : m_accounts)
    total += a.unread;

  if (QFile f(unreadCountFile());
      f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    f.write(QByteArray::number(total));
    f.close();
  }

  if (total > 0) {
    // Chats, not messages: what is summed here is one per conversation with
    // something unread in it.
    m_restoreAction->setText(tr("Restore") + " | " + QString::number(total) +
                             " " + (total > 1 ? tr("chats") : tr("chat")));
    m_systemTrayIcon->setIcon(getTrayIcon(total));
    // The badge stops at "99+" because a third digit is a few pixels wide once the
    // panel has scaled the icon down; the tooltip is where the real number fits.
    //
    // It counts what the tabs count — the same figures, so the same choice of
    // muted in or out and archived in or out — and it says both numbers rather
    // than only the badge's one, split by muted where the page could tell us:
    // a hundred messages waiting in muted chats and three in the rest is a
    // different morning from the other way round.
    UnreadBreakdown sum;
    sum.mutedKnown = true;
    // The muted setting is global, so every account's detail agrees on it.
    sum.mutedInTotal = unreadCountIncludesMuted();
    for (const Account &a : m_accounts) {
      sum.chats += a.unreadDetail.chats;
      sum.messages += a.unreadDetail.messages;
      sum.mutedChats += a.unreadDetail.mutedChats;
      sum.mutedMessages += a.unreadDetail.mutedMessages;
      // One account that cannot split its count makes the whole split unsound.
      if (a.unreadDetail.chats > 0 && !a.unreadDetail.mutedKnown)
        sum.mutedKnown = false;
    }
    m_systemTrayIcon->setToolTip(trayTooltipText(sum));
    // The window/taskbar icon needs the badge composited over the
    // high-resolution app icon, not the 64px tray artwork, or a HiDPI panel
    // upscales it to a blur (#112). The tray icon above keeps its own artwork.
    setWindowIcon(appWindowIconWithBadge(total));
  } else {
    m_restoreAction->setText(tr("Restore"));
    // Route the idle icon through getTrayIcon(0) too, so it honours the
    // monochrome choice and the connection state instead of always showing the
    // fixed colour icon (issue #14: monochrome appeared to do nothing whenever
    // there were no unread messages).
    m_systemTrayIcon->setIcon(getTrayIcon(0));
    m_systemTrayIcon->setToolTip(trayTooltipText(UnreadBreakdown{}));
    setWindowIcon(appWindowIcon());
  }

  updateLauncherBadge(total);
}

// Broadcast the unread total as a taskbar badge using the com.canonical.Unity
// LauncherEntry protocol. It is a plain session-bus signal — no libunity, no
// dependency — that KDE Plasma's task manager and GNOME's Dash-to-Dock (among
// others) listen for and paint as a count on the app's launcher/task button
// (issue #122). Desktops that don't implement it simply ignore the signal.
void MainWindow::updateLauncherBadge(int count) {
#ifdef Q_OS_LINUX
  QDBusMessage signal = QDBusMessage::createSignal(
      QStringLiteral("/net/shakaran/whatly/LauncherEntry"),
      QStringLiteral("com.canonical.Unity.LauncherEntry"),
      QStringLiteral("Update"));
  QVariantMap props;
  props.insert(QStringLiteral("count"), static_cast<qlonglong>(count));
  props.insert(QStringLiteral("count-visible"), count > 0);
  signal << QStringLiteral("application://net.shakaran.whatly.desktop")
         << props;
  QDBusConnection::sessionBus().send(signal);
#else
  Q_UNUSED(count);
#endif
}
