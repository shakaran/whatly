// Notifications: how they are shown and what their buttons do.
#include "mainwindow.h"

#include "accounttabbar.h"
#include "chatnav.h"
#include "common.h"
#include "identicons.h"
#include "messaging.h"
#include "notificationreply.h"
#include "notificationrules.h"
#include "portalnotification.h"
#include "quickreply.h"
#include "scheduledmessages.h"
#include "settingsmanager.h"
#include "webenginenotifproxy.h"
#include "webview.h"

#include <QApplication>
#include <QDateTime>
#include <QDebug>
#include <QGuiApplication>
#include <QLocale>
#include <QScreen>
#include <QSystemTrayIcon>
#include <QWidget>

#include <memory>
#include <utility>

#ifdef Q_OS_LINUX
#include <QDBusArgument>
#endif

// ── Notifications ─────────────────────────────────────────────────────────────

void MainWindow::showNotification(QString title, QString message) {
  if (SettingsManager::instance()
          .settings()
          .value("disableNotificationPopups", false)
          .toBool())
    return;

  if (title.isEmpty())
    title = QApplication::applicationDisplayName();

  if (SettingsManager::instance()
              .settings()
              .value("notificationCombo", 0)
              .toInt() == 0) {
    auto timeout = SettingsManager::instance()
                       .settings()
                       .value("notificationTimeOut", 9000)
                       .toInt();

#ifdef Q_OS_LINUX
    auto ntf = notify(title, message, timeout);
    QObject::connect(ntf.get(), &Notification::Event::actionInvoked, this,
                     [this] (const QString & action) {
                       qDebug() << "Action: " << action;
                       if (action == "open")
                         this->notificationClicked();
                     });

    // Ship a high-resolution icon in the image-data hint so the logo stays
    // crisp on large notification popups (e.g. Cinnamon on Linux Mint, where a
    // 32px icon rendered blurry — issue #2). Loaded straight from resources so
    // it never depends on the icon theme resolving a big enough size, and
    // image-data takes precedence over the named icon anyway.
    ntf->setHint("image-data",
                 notificationImageHint(QPixmap(":/icons/app/icon-256.png")));
    ntf->show();
    return;
#else
    // Native notifications via the system tray (toast notifications on
    // Windows 10+); falls back to the popup below when no tray is available.
    if (m_systemTrayIcon && QSystemTrayIcon::supportsMessages()) {
      // A new toast replaces the visible one, so route messageClicked to
      // the handler of the most recent notification only.
      disconnect(m_trayNotificationClickConnection);
      m_trayNotificationClickConnection =
          connect(m_systemTrayIcon, &QSystemTrayIcon::messageClicked, this,
                  &MainWindow::notificationClicked);
      m_systemTrayIcon->showMessage(title, message, windowIcon(), timeout);
      return;
    }
#endif
  }

  auto popup = new NotificationPopup(m_webEngine);
  connect(popup, &NotificationPopup::notification_clicked, this,
          [=]() { notificationClicked(); });
  popup->style()->polish(qApp);
  popup->setMinimumWidth(300);
  popup->adjustSize();
  QScreen *scr = this->screen();
  if (scr) {
    popup->present(scr, title, message,
                   QPixmap(":/icons/app/notification/whatly-notify.png"));
  } else {
    qWarning() << "showNotification: unable to get a screen";
  }
}

void MainWindow::notificationClicked() {
  QWidget *w = frontWindow();
  w->show();
  QCoreApplication::processEvents();
  bringForward(w);
  // Quick reply: put the caret in the message box so the user can just type.
  if (m_webEngine && m_webEngine->page())
    m_webEngine->page()->runJavaScript(QuickReply::focusComposerScript());
}

QList<QPair<QString, QString>> MainWindow::notificationButtons() {
  return {{QStringLiteral("read"), tr("Mark as read")},
          {QStringLiteral("remind"), tr("Remind me in 1 hour")}};
}

void MainWindow::notificationButton(const QString &action,
                                    const QString &accountId,
                                    const QString &chat, const QString &chatId) {
  if (action == QLatin1String("remind")) {
    if (!m_scheduledMessages)
      return;
    const QDateTime when = QDateTime::currentDateTime().addSecs(60 * 60);
    m_scheduledMessages->add(QString(), chat, tr("Time to reply to this chat."),
                             when, ScheduledMessages::Recurrence::None,
                             /*reminder=*/true, accountId);
    showNotification(chat, tr("Reply reminder set for %1.")
                               .arg(QLocale().toString(when, QLocale::ShortFormat)));
    return;
  }
  if (action != QLatin1String("read"))
    return;
  // It tells the other person, so it is not for whoever finds a locked app.
  if (m_lockWidget && m_lockWidget->getIsLocked()) {
    showNotification(QString(), tr("Whatly is locked. Unlock it first."));
    return;
  }
  const auto failed = [this, chat] {
    showNotification(chat, tr("The chat could not be marked as read."));
  };
  const int i = accountIndexForId(accountId);
  WebView *view = i >= 0 ? m_accounts[i].view : nullptr;
  if (!view || !view->page())
    return failed();
  view->page()->runJavaScript(ChatNav::markReadScript(chat, chatId),
                              [failed](const QVariant &v) {
                                if (v.toString() != QLatin1String("ok"))
                                  failed();
                              });
}

#ifdef Q_OS_LINUX
// Serialize a pixmap into the freedesktop.org "image-data" notification hint.
//
// libnotify-qt's setIconFromPixmap() cannot be used: it converts to
// QImage::Format_ARGB32 and dumps the raw buffer. ARGB32 packs a pixel as the
// 32-bit value 0xAARRGGBB, so on little-endian machines the bytes land in
// memory as B,G,R,A — while the spec wants R,G,B,A. The daemon therefore reads
// red as blue and vice versa, which is why avatars showed up with swapped
// colours. Format_RGBA8888 is byte-ordered (R,G,B,A on every architecture), so
// it matches the spec exactly.
QVariant MainWindow::notificationImageHint(const QPixmap &pixmap) {
  const QImage img = pixmap.toImage().convertToFormat(QImage::Format_RGBA8888);

  QDBusArgument arg;
  arg.beginStructure();
  arg << img.width() << img.height()
      << static_cast<qint32>(img.bytesPerLine()) // rowstride
      << true                                    // has alpha
      << 8                                       // bits per sample
      << 4                                       // channels (R,G,B,A)
      // Deep copy: the argument outlives this function, so it must not
      // reference the local QImage's buffer.
      << QByteArray(reinterpret_cast<const char *>(img.constBits()),
                    static_cast<int>(img.sizeInBytes()));
  arg.endStructure();
  return QVariant::fromValue(arg);
}

Notification::EventPtr MainWindow::notify(const QString& title, const QString& body, qint32 timeout) {
  // The icon must be named after the installed icon / desktop id
  // (net.shakaran.whatly), not "whatly": the notification daemon resolves it
  // from the icon theme, and "whatly" does not exist there — especially in a
  // Flatpak, where only net.shakaran.whatly is present — so KDE showed a broken
  // "unknown app" logo (issue #38).
  Notification::EventPtr ntf = m_notifier.createNotification(title, body, kAppId);

  ntf->setTimeout(timeout);
  ntf->setCategory("im.received");
  ntf->addAction("open", tr("Open"));
  ntf->setHint("action-icons", false);
  ntf->setHintString("image-path", kAppId);
  // Ties the notification to the app's .desktop entry, so KDE labels it with the
  // app name and icon (and groups it correctly).
  ntf->setHintString("desktop-entry", kAppId);
  // Ask the notification service to play a sound for the message (issue #120).
  // "message-new-instant" is the freedesktop sound-naming-spec event for a new
  // instant message; the daemon (KDE, GNOME, ...) maps it to its own sound. Some
  // desktops stay silent without this hint, so it is on by default.
  if (SettingsManager::instance()
          .settings()
          .value("notificationSound", true)
          .toBool())
    ntf->setHintString("sound-name", "message-new-instant");
  return ntf;
}
#endif
// Decide, once, whether desktop notifications go through the XDG portal instead
// of libnotify. The "notificationBackend" setting is "auto" (default), "portal"
// or "libnotify": auto uses the portal only inside a Flatpak sandbox where it is
// available, so a normal desktop install keeps its existing libnotify path.
bool MainWindow::usePortalNotifications() {
#if defined(Q_OS_LINUX)
  const QString backend = SettingsManager::instance()
                              .settings()
                              .value("notificationBackend", "auto")
                              .toString();
  if (backend == QLatin1String("libnotify"))
    return false;
  const bool want = (backend == QLatin1String("portal")) ||
                    (backend == QLatin1String("auto") &&
                     PortalNotification::inFlatpak());
  if (!want)
    return false;
  if (!m_portalNotifier) {
    m_portalNotifier = new PortalNotification(this);
    connect(m_portalNotifier, &PortalNotification::activated, this,
            [this](const QString &id) {
              if (auto proxy = m_portalProxies.take(id).first) {
                proxy->invoke(&QWebEngineNotification::click);
                this->notificationClicked();
              }
            });
    connect(m_portalNotifier, &PortalNotification::buttonPressed, this,
            [this](const QString &id, const QString &action) {
              const auto [proxy, accountId] = m_portalProxies.take(id);
              if (proxy)
                notificationButton(action, accountId, proxy->notif->title(),
                                   proxy->notif->tag());
            });
  }
  return PortalNotification::isAvailable();
#else
  return false;
#endif
}

void MainWindow::setNotificationPresenter(QWebEngineProfile *profile,
                                          const QString &accountId) {
  if (m_webengine_notifier_popup != nullptr) {
    m_webengine_notifier_popup->close();
    m_webengine_notifier_popup->deleteLater();
  }

  m_webengine_notifier_popup = new NotificationPopup(m_webEngine);
  connect(m_webengine_notifier_popup, &NotificationPopup::notification_clicked,
          this, [this]() { notificationClicked(); });
  connect(m_webengine_notifier_popup, &NotificationPopup::buttonPressed, this,
          [this](const QString &action) {
            const auto *popup = m_webengine_notifier_popup;
            notificationButton(action, popup->property("account").toString(),
                               popup->property("chat").toString(),
                               popup->property("chatId").toString());
          });

  profile->setNotificationPresenter(
      [this, accountId](std::unique_ptr<QWebEngineNotification> notification) {
        QSettings &settings = SettingsManager::instance().settings();
        if (settings.value("disableNotificationPopups", false).toBool())
          return;

        // Boss key active: every window is hidden, so a message popup would
        // reveal exactly what the hide was meant to conceal. Unread badges still
        // update (that is on the page title, elsewhere).
        if (m_bossHidden)
          return;

        // Do Not Disturb / keyword rules: suppress popups inside the DND window
        // unless a highlight keyword matches. Unread badges still update because
        // that happens elsewhere, on the page title.
        if (notification &&
            !NotificationRules::shouldNotify(QDateTime::currentDateTime(),
                                             notification->title(),
                                             notification->message()))
          return;

        const int accIdx = accountIndexForId(accountId);
        const QString accName =
            (accIdx >= 0 && accIdx < m_accounts.size()) ? m_accounts[accIdx].name
                                                        : QString();
        const QString displayTitle =
            notification
                ? AccountIdentity::formatNotificationTitle(
                      accName, notification->title(), m_accounts.size() > 1)
                : QString();
        AccountIdentity::playSound(AccountIdentity::sound(accountId));

        int notificationCombo = settings.value("notificationCombo", 0).toInt();
        int timeout = settings.value("notificationTimeOut", 9000).toInt();

        if (notificationCombo == 0) {
#ifdef Q_OS_LINUX
          // Wrap the notification in the lifetime-managing proxy up front so both
          // the portal and libnotify paths can use it safely.
          auto proxy = WebEngineNotifProxy::create(std::move(notification));

          // Flatpak-friendly path: dispatch through the XDG portal when it is the
          // chosen/available backend, routing the activation back to this
          // notification. Falls through to libnotify when the send fails.
          if (usePortalNotifications() && m_portalNotifier) {
            const QString id =
                QStringLiteral("whatly-%1").arg(++m_portalNotifSeq);
            if (m_portalNotifier->send(id, displayTitle,
                                       proxy->notif->message(),
                                       notificationButtons())) {
              m_portalProxies.insert(id, {proxy, accountId});
              proxy->invoke(&QWebEngineNotification::show);
              return;
            }
          }
          // Build the per-contact identicon once; both the inline-reply path
          // and the libnotify path below reuse it.
          QPixmap pix = [proxy](auto img) {
            return Identicons::colorCount(img) > 2
                ? QPixmap::fromImage(img)
                : Identicons::letterTile(proxy->notif->title(), QSize(128, 128));
          } (proxy->notif->icon());

          // Inline-reply path (idea #2): where the server supports it and the
          // user has it on, post through org.freedesktop.Notifications with a
          // reply field so the message can be answered without opening a window.
          if (ensureInlineReply()) {
            const QString chat = proxy->notif->title();
            const quint32 id = m_notificationReply->notify(
                QStringLiteral("Whatly"), displayTitle, proxy->notif->message(),
                Identicons::clipRRect(pix).toImage(), timeout, tr("Reply"),
                tr("Reply to %1…").arg(chat), notificationButtons());
            if (id) {
              m_replyNotifs.insert(id, {proxy, chat, accountId});
              proxy->invoke(&QWebEngineNotification::show);
              return;
            }
          }

          auto ntf = notify(displayTitle, proxy->notif->message(), timeout);
          ntf->setHint("image-data", notificationImageHint(
                                        Identicons::clipRRect(pix) /* for eyecandy */));
          for (const auto &[action, label] : notificationButtons())
            ntf->addAction(action, label);
          connect(ntf.get(), &Notification::Event::actionInvoked, this,
              [this, proxy, accountId](const QString & action) {
                if (action != "open")
                  return notificationButton(action, accountId,
                                            proxy->notif->title(),
                                            proxy->notif->tag());
                proxy->invoke(&QWebEngineNotification::click);
                this->notificationClicked();
              });

          connect(ntf.get(), &Notification::Event::closed, this,
              [this, proxy](Notification::ClosingReason reason) {
                proxy->invoke(&QWebEngineNotification::close);
              });

          ntf->show();
          proxy->invoke(&QWebEngineNotification::show);
          return;
#else
          // Native notifications via the system tray (toast notifications on
          // Windows 10+); falls back to the popup below when no tray is
          // available.
          if (m_systemTrayIcon && QSystemTrayIcon::supportsMessages()) {
            // Use Proxy to manage lifecycle of QWebEngineNotification safely
            auto proxy = WebEngineNotifProxy::create(std::move(notification));
            // Use locally generated identicon when
            // QWebEngine (or whatsapp) passes blank
            // image
            QPixmap pix = [proxy](auto img) {
              return Identicons::colorCount(img) > 2
                  ? QPixmap::fromImage(img)
                  : Identicons::letterTile(proxy->notif->title(), QSize(128, 128));
            } (proxy->notif->icon());
            // A new toast replaces the visible one, so route messageClicked
            // to the handler of the most recent notification only.
            disconnect(m_trayNotificationClickConnection);
            m_trayNotificationClickConnection = connect(
                m_systemTrayIcon, &QSystemTrayIcon::messageClicked, this,
                [this, proxy]() {
                  proxy->invoke(&QWebEngineNotification::click);
                  this->notificationClicked();
                });
            m_systemTrayIcon->showMessage(
                displayTitle, proxy->notif->message(),
                QIcon(Identicons::clipRRect(pix) /* for eyecandy */), timeout);
            proxy->invoke(&QWebEngineNotification::show);
            return;
          }
#endif
        }

        if (!m_webengine_notifier_popup) {
          qWarning() << "Popup is not available!";
          return;
        }

        m_webengine_notifier_popup->setMinimumWidth(300);
        // The screen this window lives on, not the primary one. On a
        // multi-monitor desk the popup used to appear on whichever screen the
        // system called primary, which is often not the one the user is
        // looking at. QWidget::screen() already falls back to the primary
        // screen when the window has no handle yet.
        QScreen *screen = this->screen();
        if (!screen) {
          const auto screens = QGuiApplication::screens();
          if (!screens.isEmpty()) {
            screen = screens.first();
          } else {
            qWarning() << "showNotification: unable to get any screen";
            return;
          }
        }
        m_webengine_notifier_popup->setAccentColor(
            AccountIdentity::color(accountId));
        m_webengine_notifier_popup->setProperty("account", accountId);
        m_webengine_notifier_popup->setProperty("chat", notification->title());
        m_webengine_notifier_popup->setProperty("chatId",
                                                notification->tag());
        m_webengine_notifier_popup->setButtons(notificationButtons());
        m_webengine_notifier_popup->present(screen, notification);
      });
}

// ── Inline-reply notifications (idea #2) ────────────────────────────────────

bool MainWindow::ensureInlineReply() {
  if (!NotificationRules::inlineReplyEnabled())
    return false;
  if (!m_notificationReply) {
    m_notificationReply = new NotificationReply(this);

    // A typed reply: send it straight to the chat the notification was for,
    // through the existing name-sender automation (opens the chat by exact
    // title and sends; no window navigation needed).
    connect(m_notificationReply, &NotificationReply::replied, this,
            [this](quint32 id, const QString &text) {
              auto it = m_replyNotifs.find(id);
              if (it == m_replyNotifs.end())
                return;
              const QString chat = it->chat;
              m_replyNotifs.erase(it);
              const QString body = text.trimmed();
              if (body.isEmpty())
                return;
              // App Lock gate (issue #41): a locked app must not send an
              // inline-reply from the notification. (This path calls
              // sendByNameViaWeb directly, not commandSend.)
              if (m_lockWidget && m_lockWidget->getIsLocked()) {
                showNotification(QApplication::applicationDisplayName(),
                                 tr("Whatly is locked. Unlock it to send "
                                    "messages."));
                return;
              }
              Messaging::Recipient r;
              r.kind = Messaging::RecipientKind::ContactName;
              r.value = chat;
              r.raw = chat;
              sendByNameViaWeb(r, body, QString());
            });

    // A plain click still opens the conversation, like the other backends.
    connect(m_notificationReply, &NotificationReply::actionInvoked, this,
            [this](quint32 id, const QString &action) {
              auto it = m_replyNotifs.find(id);
              if (it == m_replyNotifs.end())
                return;
              if (action == QLatin1String("inline-reply"))
                return; // the text arrives in replied()
              WebEngineNotifProxyPtr proxy = it->proxy;
              const QString chat = it->chat, accountId = it->accountId;
              m_replyNotifs.erase(it);
              if (action != QLatin1String("default") &&
                  action != QLatin1String("open"))
                return notificationButton(action, accountId, chat,
                                          proxy->notif->tag());
              if (proxy)
                proxy->invoke(&QWebEngineNotification::click);
              notificationClicked();
            });

    connect(m_notificationReply, &NotificationReply::closed, this,
            [this](quint32 id, quint32) {
              auto it = m_replyNotifs.find(id);
              if (it == m_replyNotifs.end())
                return;
              WebEngineNotifProxyPtr proxy = it->proxy;
              m_replyNotifs.erase(it);
              if (proxy)
                proxy->invoke(&QWebEngineNotification::close);
            });
  }
  return m_notificationReply->isAvailable();
}
