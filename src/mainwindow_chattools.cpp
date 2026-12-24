// What can be done with a chat besides reading it: export, reminders, pending replies, and Do Not Disturb.
#include "mainwindow.h"

#include "awaitingreply.h"
#include "unreadinbox.h"
#include "bulkexport.h"
#include "chatexport.h"
#include "chatnav.h"
#include "chatsearch.h"
#include "common.h"
#include "notificationrules.h"
#include "scheduledmessages.h"
#include "translator.h"

#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProgressDialog>
#include <QStandardPaths>
#include <QTimer>
#include <QWidget>

// ── Export the open conversation (idea #9) ──────────────────────────────────

void MainWindow::exportCurrentChat() {
  if (!m_webEngine || !m_webEngine->page()) {
    showNotification(tr("Export chat"), tr("No conversation is open."));
    return;
  }
  if (m_exportPollTimer && m_exportPollTimer->isActive()) {
    showNotification(tr("Export chat"), tr("An export is already running."));
    return;
  }

  const QString baseDir = QFileDialog::getExistingDirectory(
      this, tr("Choose a folder for the exported chat"),
      QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
  if (baseDir.isEmpty())
    return;

  auto *progress = new QProgressDialog(
      tr("Collecting messages… scrolling through the conversation."),
      tr("Cancel"), 0, 0, this);
  progress->setWindowTitle(tr("Export chat"));
  progress->setWindowModality(Qt::NonModal);
  progress->setMinimumDuration(0);
  progress->setValue(0);
  progress->show();

  // Kick the async page collector; it stores its result on window.__whatlyExport.
  m_webEngine->page()->runJavaScript(ChatExport::collectorScript());

  if (!m_exportPollTimer)
    m_exportPollTimer = new QTimer(this);
  m_exportPollTimer->setInterval(600);

  QWidget *pageOwner = m_webEngine;
  auto finish = [this, progress]() {
    if (m_exportPollTimer)
      m_exportPollTimer->stop();
    if (m_exportPollTimer)
      m_exportPollTimer->disconnect();
    progress->close();
    progress->deleteLater();
  };

  connect(progress, &QProgressDialog::canceled, this, [finish, this]() {
    finish();
    // Best-effort: let the page abandon the collector on the next reload.
    if (m_webEngine && m_webEngine->page())
      m_webEngine->page()->runJavaScript(
          QStringLiteral("window.__whatlyExport={status:'cancelled'};"));
  });

  connect(m_exportPollTimer, &QTimer::timeout, this,
          [this, progress, baseDir, finish, pageOwner]() {
            if (!m_webEngine || m_webEngine != pageOwner || !m_webEngine->page()) {
              finish();
              return;
            }
            m_webEngine->page()->runJavaScript(
                ChatExport::statusScript(), [this, progress, baseDir, finish](
                                                const QVariant &v) {
                  const QJsonObject st =
                      QJsonDocument::fromJson(v.toString().toUtf8()).object();
                  const QString status = st.value("status").toString();
                  if (status == QLatin1String("running")) {
                    const int count = st.value("count").toInt();
                    progress->setLabelText(
                        tr("Collecting messages… (%1 so far)").arg(count));
                    return;
                  }
                  if (status == QLatin1String("error")) {
                    finish();
                    showNotification(tr("Export chat"),
                                     tr("Could not read the conversation: %1")
                                         .arg(st.value("error").toString()));
                    return;
                  }
                  if (status != QLatin1String("done"))
                    return; // "none"/"cancelled": stop quietly next tick
                  // Pull the full payload once, then write it out.
                  finish();
                  writeChatExport(baseDir);
                });
          });
  m_exportPollTimer->start();
}

// Reads window.__whatlyExport (the completed payload) and writes the files.
void MainWindow::writeChatExport(const QString &baseDir) {
  if (!m_webEngine || !m_webEngine->page())
    return;
  m_webEngine->page()->runJavaScript(
      QStringLiteral("JSON.stringify(window.__whatlyExport||{})"),
      [this, baseDir](const QVariant &v) {
        const QJsonObject root =
            QJsonDocument::fromJson(v.toString().toUtf8()).object();
        const QString chatName = root.value("chat").toString(tr("chat"));
        const QJsonArray raw = root.value("messages").toArray();

        QHash<QString, QByteArray> media;
        const QList<ChatExport::Message> msgs = ChatExport::parse(raw, &media);

        const QString folderName = QStringLiteral("%1 - %2").arg(
            ChatExport::sanitizeFileName(chatName),
            QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd")));
        QDir dir(baseDir);
        if (!dir.mkpath(folderName)) {
          showNotification(tr("Export chat"),
                           tr("Could not create the export folder."));
          return;
        }
        dir.cd(folderName);

        bool ok = true;
        QFile txt(dir.filePath(QStringLiteral("chat.txt")));
        if (txt.open(QIODevice::WriteOnly | QIODevice::Text))
          txt.write(ChatExport::buildTranscript(chatName, msgs).toUtf8());
        else
          ok = false;
        QFile js(dir.filePath(QStringLiteral("chat.json")));
        if (js.open(QIODevice::WriteOnly))
          js.write(ChatExport::buildJson(msgs));
        else
          ok = false;

        int savedMedia = 0;
        if (!media.isEmpty() && dir.mkpath(QStringLiteral("media"))) {
          for (auto it = media.constBegin(); it != media.constEnd(); ++it) {
            QFile f(dir.filePath(QStringLiteral("media/") + it.key()));
            if (f.open(QIODevice::WriteOnly)) {
              f.write(it.value());
              ++savedMedia;
            }
          }
        }

        if (!ok) {
          showNotification(tr("Export chat"),
                           tr("The export could not be fully written."));
          return;
        }
        showNotification(tr("Export chat"),
                         tr("Saved %1 messages and %2 media files to %3")
                             .arg(msgs.size())
                             .arg(savedMedia)
                             .arg(dir.absolutePath()));
      });
}

// ── Manual Do Not Disturb (idea #10) ────────────────────────────────────────
void MainWindow::refreshDndUi() {
  const QDateTime now = QDateTime::currentDateTime();
  const bool active = NotificationRules::manualDndActive(now);
  if (m_dndAction) {
    // Set programmatically without re-entering setDndManual().
    const QSignalBlocker block(m_dndAction);
    m_dndAction->setChecked(active);
  }
  if (!m_dndExpiryTimer) {
    m_dndExpiryTimer = new QTimer(this);
    m_dndExpiryTimer->setSingleShot(true);
    connect(m_dndExpiryTimer, &QTimer::timeout, this,
            &MainWindow::refreshDndUi);
  }
  m_dndExpiryTimer->stop();
  // Uncheck the action the moment a timed snooze runs out (gating is already
  // live via shouldNotify; this just keeps the visible state honest).
  const QDateTime until = NotificationRules::manualDndUntil();
  if (active && !NotificationRules::manualDndIndefinite() && until.isValid()) {
    const qint64 ms = now.msecsTo(until);
    if (ms > 0)
      m_dndExpiryTimer->start(int(qMin<qint64>(ms, 24LL * 60 * 60 * 1000)));
  }
}

void MainWindow::dndToast(const QString &message) {
  if (m_webEngine && m_webEngine->page())
    m_webEngine->page()->runJavaScript(Translate::toastScript(message, false));
}

void MainWindow::setDndManual(bool on) {
  if (on)
    NotificationRules::dndOnIndefinite();
  else
    NotificationRules::dndOff();
  refreshDndUi();
  dndToast(on ? tr("Do Not Disturb on.") : tr("Do Not Disturb off."));
}

void MainWindow::dndSnoozeFor(int minutes) {
  const QDateTime until =
      QDateTime::currentDateTime().addSecs(qint64(minutes) * 60);
  NotificationRules::dndSnoozeUntil(until);
  refreshDndUi();
  dndToast(tr("Do Not Disturb on until %1.")
               .arg(QLocale().toString(until, QLocale::ShortFormat)));
}

void MainWindow::dndSnoozeUntilMorning() {
  const QDateTime now = QDateTime::currentDateTime();
  // Reuse the scheduled "end of quiet hours" as morning, falling back to 08:00.
  QTime morning = QTime::fromString(NotificationRules::dndEnd(),
                                    QStringLiteral("HH:mm"));
  if (!morning.isValid())
    morning = QTime(8, 0);
  QDateTime until(now.date(), morning);
  if (until <= now)
    until = until.addDays(1);
  NotificationRules::dndSnoozeUntil(until);
  refreshDndUi();
  dndToast(tr("Do Not Disturb on until %1.")
               .arg(QLocale().toString(until, QLocale::ShortFormat)));
}

void MainWindow::scheduleChatReminder(const QDateTime &when) {
  if (!m_webEngine || !m_webEngine->page() || !m_scheduledMessages)
    return;
  const int i = accountIndexForView(m_webEngine);
  if (i < 0)
    return;
  m_webEngine->page()->runJavaScript(
      ChatNav::currentChatNameScript(),
      [this, when, account = m_accounts[i].id](const QVariant &v) {
        const QString name = v.toString().trimmed();
        if (name.isEmpty()) {
          dndToast(tr("Open a chat to set a reply reminder."));
          return;
        }
        scheduleReminderFor(account, name, when);
      });
}

void MainWindow::scheduleReminderFor(const QString &account, const QString &chat,
                                     const QDateTime &when) {
  // A reminder (not a message): no number, never touches the page to send.
  // reminderDue reopens the chat by this name when it fires.
  m_scheduledMessages->add(QString(), chat, tr("Time to reply to this chat."), when,
                           ScheduledMessages::Recurrence::None,
                           /*reminder=*/true, account);
  dndToast(tr("Reply reminder set for %1.")
               .arg(QLocale().toString(when, QLocale::ShortFormat)));
}

void MainWindow::showChatDialog(QDialog *dialog) {
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  m_chatDialogs.removeAll(nullptr);
  m_chatDialogs.append(dialog);
  dialog->show();
}

void MainWindow::exportSeveralChats() {
  if (!m_webEngine || !m_webEngine->page())
    return;
  if (m_lockWidget && m_lockWidget->getIsLocked())
    return showNotification(QString(), tr("Whatly is locked. Unlock it first."));
  showChatDialog(new BulkExportDialog(m_webEngine->page(), this));
}

void MainWindow::searchExportedChats() {
  if (m_lockWidget && m_lockWidget->getIsLocked())
    return showNotification(QString(), tr("Whatly is locked. Unlock it first."));
  auto *dialog = new ChatSearchDialog(this);
  connect(dialog, &ChatSearchDialog::openChat, this,
          [this](const QString &name, const QString &chatId) {
            const int i = accountIndexForView(m_webEngine);
            if (i >= 0)
              openChatByName(m_accounts[i].id, name, chatId);
          });
  showChatDialog(dialog);
}

void MainWindow::showAwaitingReply() {
  const int i = accountIndexForView(m_webEngine);
  if (i < 0 || !m_webEngine->page())
    return;
  if (m_lockWidget && m_lockWidget->getIsLocked())
    return showNotification(QString(), tr("Whatly is locked. Unlock it first."));
  const QString account = m_accounts[i].id;
  auto *dialog = new AwaitingReplyDialog(m_webEngine->page(), this);
  connect(dialog, &AwaitingReplyDialog::openChat, this,
          [this, account](const QString &name) { openChatByName(account, name); });
  connect(dialog, &AwaitingReplyDialog::remind, this, [this, account](const QString &name) {
    scheduleReminderFor(account, name,
                        QDateTime(QDate::currentDate().addDays(1), QTime(9, 0)));
  });
  showChatDialog(dialog);
}

void MainWindow::showUnreadInbox() {
  if (m_lockWidget && m_lockWidget->getIsLocked())
    return showNotification(QString(), tr("Whatly is locked. Unlock it first."));
  auto *dialog = new UnreadInboxDialog(
      [this] {
        QList<UnreadInboxDialog::Source> out;
        for (const Account &a : std::as_const(m_accounts))
          out << UnreadInboxDialog::Source{a.id, a.name, pageOf(a), a.recentUnread};
        return out;
      },
      this);
  connect(dialog, &UnreadInboxDialog::openChat, this, &MainWindow::openChatByName);
  connect(dialog, &UnreadInboxDialog::remind, this,
          [this](const QString &account, const QString &name) {
            scheduleReminderFor(
                account, name,
                QDateTime(QDate::currentDate().addDays(1), QTime(9, 0)));
          });
  showChatDialog(dialog);
}
