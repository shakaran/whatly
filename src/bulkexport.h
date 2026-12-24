#ifndef BULKEXPORT_H
#define BULKEXPORT_H

#include "chatexport.h"

#include <QDialog>
#include <QJsonArray>
#include <QPointer>
#include <QStringList>
#include <functional>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QWebEnginePage;

// Exports several chats, one after another, each to a folder of its own.
//
// It reads WhatsApp Web's own message store instead of the screen, so no chat is
// opened and nobody is told that their messages were read. What it can reach is
// what WhatsApp has given this computer; older messages stay on the phone.
//
// Exporting again adds to what is there. Nothing already exported is dropped,
// even if WhatsApp no longer has it.
class BulkExporter : public QObject {
  Q_OBJECT
public:
  struct Chat {
    QString id;
    QString name;
  };
  struct Options {
    QString dir;
    bool media = true;
    bool onlyNew = true;
  };

  explicit BulkExporter(QWebEnginePage *page, QObject *parent = nullptr);

  void start(const QList<Chat> &chats, const Options &options);
  void cancel();
  bool isRunning() const { return m_running; }

  // Where the exports go, as chosen in the window.
  static QString folder();

  // JSON [{"id","name"}], most recent first.
  static QString listScript();

signals:
  void progress(const QString &chatId, int messages);
  void chatDone(const QString &chatId, int newMessages, const QString &error);
  void finished();

private:
  void run(const QString &js, std::function<void(const QVariant &)> then);
  void later(void (BulkExporter::*step)());
  void nextChat();
  void pollMessages();
  void readPage();
  void nextMedia();
  void pollMedia();
  void write();
  void done(const QString &error);
  QString prepareFolder(); // an error, or ""

  QPointer<QWebEnginePage> m_page;
  QList<Chat> m_queue;
  Chat m_chat;
  Options m_options;
  bool m_running = false;
  int m_generation = 0; // answers to a cancelled run are ignored
  QString m_folder;
  QList<ChatExport::Message> m_before;
  QJsonArray m_records;
  QList<ChatExport::Message> m_messages;
  int m_at = 0;
};

class BulkExportDialog : public QDialog {
  Q_OBJECT
public:
  explicit BulkExportDialog(QWebEnginePage *page, QWidget *parent = nullptr);
  void reject() override;

private:
  void fill(const QString &json);
  void begin();
  void refresh();
  QListWidget *m_list;
  QLineEdit *m_filter;
  QLineEdit *m_folder;
  QCheckBox *m_media;
  QCheckBox *m_onlyNew;
  QLabel *m_status;
  QPushButton *m_export;
  QPushButton *m_open;
  BulkExporter *m_exporter;
  int m_messages = 0;
  QStringList m_failed;
  int m_done = 0;
};

#endif // BULKEXPORT_H
