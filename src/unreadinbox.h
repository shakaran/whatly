#ifndef UNREADINBOX_H
#define UNREADINBOX_H

#include <QDialog>
#include <QHash>
#include <QJsonArray>
#include <QPointer>

#include <functional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;
class QTreeWidget;
class QWebEnginePage;

// The unread chats of every account in one list.
class UnreadInboxDialog : public QDialog {
  Q_OBJECT
public:
  struct Source {
    QString id;
    QString name;
    QWebEnginePage *page = nullptr;    // null while the account is unloaded
    QList<QPair<QString, int>> known; // what it reported before that
  };
  // `sources` is asked again on every refresh: accounts come and go.
  explicit UnreadInboxDialog(std::function<QList<Source>()> sources,
                             QWidget *parent = nullptr);

  // Returns JSON [{"id","name","count","t","muted"}], newest first, without
  // archived and locked chats, or "" if WhatsApp has not loaded yet.
  static QString script();

signals:
  // `chatId` is empty for an account that is not loaded.
  void openChat(const QString &account, const QString &name,
                const QString &chatId);
  void remind(const QString &account, const QString &name);

private:
  void refresh();
  void rebuild();
  void markRead();

  std::function<QList<Source>()> m_sources;
  QHash<QString, QJsonArray> m_chats; // by account, the last good answer
  QTimer *m_timer;
  QLineEdit *m_search;
  QComboBox *m_account;
  QTreeWidget *m_list;
  QLabel *m_status;
  QPushButton *m_open, *m_read, *m_remind;
};

#endif // UNREADINBOX_H
