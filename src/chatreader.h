#ifndef CHATREADER_H
#define CHATREADER_H

#include "localapi.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>

class QWebEnginePage;

// Answers the local API's read requests from a WhatsApp Web page. One at a time:
// reading a named chat opens it, and two of those at once would each hand back
// the other's messages.
class ChatReader : public QObject {
  Q_OBJECT
public:
  explicit ChatReader(QObject *parent = nullptr) : QObject(parent) {}

  // `reply` is called exactly once, possibly before this returns.
  void read(QWebEnginePage *page, const LocalApi::ReadCommand &cmd,
            const LocalApi::ReadReply &reply);

private:
  void readChats();
  void openChat();
  void pollMessages();
  void pollHistory();
  void finish(int status, const QByteArray &json);
  void fail(int status, const QString &message);

  QPointer<QWebEnginePage> m_page;
  LocalApi::ReadCommand m_cmd;
  LocalApi::ReadReply m_reply; // set while a request is in flight
  QString m_previous;          // the last poll, to tell when the chat has settled
  bool m_opened = false;       // this request clicked a chat open
  QByteArray m_before;         // the messages on screen before that click
  QElapsedTimer m_clock;
  quint64 m_generation = 0; // drops late page callbacks from a finished request
};

#endif // CHATREADER_H
