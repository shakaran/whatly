#ifndef AWAITINGREPLY_H
#define AWAITINGREPLY_H

#include <QDialog>
#include <QJsonArray>
#include <QPointer>

class QCheckBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTreeWidget;
class QWebEnginePage;

// The chats where the last word was yours and nobody has answered for some days.
class AwaitingReplyDialog : public QDialog {
  Q_OBJECT
public:
  explicit AwaitingReplyDialog(QWebEnginePage *page, QWidget *parent = nullptr);

  // Leaves JSON [{"id","name","t","group"}] in window.__whatlyAwaiting, or
  // {"error":true}. Archived and locked chats are left out, and so is your own.
  static QString script();

signals:
  void openChat(const QString &name);
  void remind(const QString &name);

private:
  void poll(int tries);
  void refresh();
  QPointer<QWebEnginePage> m_page;
  QJsonArray m_chats;
  QSpinBox *m_days;
  QCheckBox *m_groups;
  QTreeWidget *m_list;
  QLabel *m_status;
  QPushButton *m_open;
  QPushButton *m_remind;
};

#endif // AWAITINGREPLY_H
