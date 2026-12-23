#ifndef SCHEDULEDMESSAGES_H
#define SCHEDULEDMESSAGES_H

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>

// Schedules WhatsApp messages to be sent at a future time (issue #250).
//
// The schedule is persisted to disk, so a message still goes out even if the
// app was closed when it came due: on the next launch, once WhatsApp Web has
// loaded, any overdue message is sent as a catch-up. While the app is open a
// timer polls for due messages — the "listener" case.
//
// The manager itself never touches Qt WebEngine. When a message is due it emits
// sendRequested(); MainWindow turns that into the actual page automation and
// calls reportResult() back with the outcome. One message is in flight at a
// time, so a failing send can never wedge the queue (a stuck send times out).
class ScheduledMessages : public QObject {
  Q_OBJECT
public:
  enum class Status { Pending, Sent, Failed };

  // How a schedule repeats. None fires once; the others reschedule to the next
  // occurrence after each successful fire.
  enum class Recurrence { None, Daily, Weekdays, Weekly };

  struct Entry {
    QString id;
    QString number; // digits only, international format
    QString name;   // optional label shown in the UI
    QString text;
    QDateTime dueAt;
    QDateTime createdAt;
    Status status = Status::Pending;
    QString error; // set when status == Failed
    Recurrence recurrence = Recurrence::None;
    bool reminder = false; // true = notify me instead of sending a message
    // Reminders only: whose chat it is. Null when it was not recorded; empty is
    // the default account.
    QString account;
    int retries = 0;       // automatic ones already used for this occurrence
    QDateTime retryAt;     // set while waiting for one
    bool maybeSent = false; // the last failure came after pressing Send

    QDateTime nextTry() const { return retryAt.isValid() ? retryAt : dueAt; }
  };

  explicit ScheduledMessages(QObject *parent = nullptr);

  QList<Entry> entries() const { return m_entries; }

  // Adds a message and returns its id. number is normalised to digits only.
  QString add(const QString &number, const QString &name, const QString &text,
              const QDateTime &dueAt,
              Recurrence recurrence = Recurrence::None, bool reminder = false,
              const QString &account = QString());

  // The next time a recurring schedule should fire after `from` (>= from's day).
  // Recurrence::None returns an invalid QDateTime. Pure and unit-tested.
  static QDateTime nextOccurrence(const QDateTime &from, Recurrence recurrence);

  static QString recurrenceLabel(Recurrence recurrence);
  void remove(const QString &id);
  void removeCompleted(); // drop everything already Sent or Failed

  // MainWindow reports the outcome of a send it was asked to perform. A failure
  // is tried again by itself only when `error` is one of these, which mean that
  // nothing was sent: anything else could end in the message going out twice.
  static const QString kNotOpened; // the chat never opened
  static const QString kNoWindow;  // there was no page to send it from
  void reportResult(const QString &id, bool ok, const QString &error);

  // The user asks for a Failed message to be sent again, now.
  void retry(const QString &id);

  // Begin polling and immediately process anything already overdue. Safe to
  // call more than once (only the first call starts the timer).
  void start();

  // Persistent script that lives in the page and performs the send; and the
  // one-shot starter that opens the chat for a specific job. Kept here so the
  // whole feature reads in one place, even though MainWindow injects them.
  static QString senderScriptSource();
  static QString startJobScript(const QString &id, const QString &number,
                                const QString &text);

  static QString statusLabel(Status status);

signals:
  // Emitted when a message comes due: MainWindow should open the chat and send.
  void sendRequested(const QString &id, const QString &number,
                     const QString &text);
  // Emitted when a reminder (not a message) comes due: MainWindow should show a
  // desktop notification. Reminders never touch the page.
  void reminderDue(const QString &id, const QString &name, const QString &text,
                   const QString &account);
  // Emitted when a message is given up on, for MainWindow to tell the user. By
  // then a recurring one is already waiting for its next occurrence.
  void failed(const QString &to, const QString &error, bool maybeSent);
  // Emitted whenever the list or a status changes (the dialog listens).
  void changed();

private:
  void load();
  void save() const;
  void checkDue();
  void advanceOrComplete(Entry &e);
  void handleFailure(Entry &e, const QString &error);
  QString storagePath() const;
  Entry *find(const QString &id);

  QList<Entry> m_entries;
  QString m_sendingId;         // the one message currently in flight, if any
  QDateTime m_sendingSince;    // to time out a wedged send
  class QTimer *m_timer = nullptr;
  bool m_started = false;
};

#endif // SCHEDULEDMESSAGES_H
