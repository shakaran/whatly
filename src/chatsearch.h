#ifndef CHATSEARCH_H
#define CHATSEARCH_H

#include "chatexport.h"

#include <QDialog>
#include <QList>

#include <atomic>
#include <memory>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QThread;
class QTimer;
class QTreeWidget;

// Search in the chats that were exported (see BulkExporter), all at once. The
// files are read when the window opens and forgotten when it closes: no index
// and no other copy of the messages is written.
namespace ChatSearch {

struct Chat {
  QString id;     // WhatsApp's; empty in an export of a single chat
  QString name;   // its folder's
  QString folder;
  QList<ChatExport::Message> messages;
  QStringList folded; // the text of each, as fold() leaves it
};
struct Hit {
  int chat;
  int message;
};

// Without case or accents.
QString fold(const QString &text);
QList<Chat> load(const QString &dir, const std::atomic<bool> &stop);
// Messages with every word of `query`, or with it whole if it is in quotes, the
// newest first. `chat` is -1 for all; `since` is in seconds, 0 for any date.
QList<Hit> find(const QList<Chat> &chats, const QString &query, int chat = -1,
                qint64 since = 0);
// One line of a message, with the first word that matched in sight.
QString excerpt(const QString &text, const QString &query);

} // namespace ChatSearch

class ChatSearchDialog : public QDialog {
  Q_OBJECT
public:
  explicit ChatSearchDialog(QWidget *parent = nullptr);
  ~ChatSearchDialog() override;

signals:
  void openChat(const QString &name, const QString &chatId);

private:
  void load();
  void search();
  void showContext();
  QString m_dir;
  std::shared_ptr<QList<ChatSearch::Chat>> m_chats;
  std::atomic<bool> m_stop{false};
  QThread *m_loader = nullptr;
  QTimer *m_wait;
  QLineEdit *m_query;
  QComboBox *m_chat, *m_date;
  QTreeWidget *m_list;
  QPlainTextEdit *m_context;
  QLabel *m_status;
  QPushButton *m_open, *m_folder;
};

#endif // CHATSEARCH_H
