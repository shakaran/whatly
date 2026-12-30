#include "chatreader.h"
#include "chatnav.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QWebEnginePage>

#include <utility>

namespace {
constexpr int kPollMs = 300;
// openChatByNameScript itself keeps looking for up to 5 s.
constexpr int kOpenTimeoutMs = 9000;
// How long a chat that was just opened may look empty before that is believed.
constexpr int kEmptyGraceMs = 5000;
// For a page that never calls back at all.
constexpr int kHardTimeoutMs = 12000;

QByteArray messagesOf(const QJsonObject &answer) {
  return QJsonDocument(answer.value(QStringLiteral("messages")).toArray())
      .toJson(QJsonDocument::Compact);
}
} // namespace

void ChatReader::read(QWebEnginePage *page, const LocalApi::ReadCommand &cmd,
                      const LocalApi::ReadReply &reply) {
  if (m_reply) {
    reply(409, LocalApi::jsonField(
                   QStringLiteral("error"),
                   QStringLiteral("Whatly is busy with another read. Try again.")));
    return;
  }
  m_page = page;
  m_cmd = cmd;
  m_reply = reply;
  m_previous.clear();
  m_opened = false;
  m_before.clear();
  m_clock.start();
  const quint64 gen = ++m_generation;
  if (!m_page)
    return fail(503, QStringLiteral("No WhatsApp window is open."));

  QTimer::singleShot(kHardTimeoutMs, this, [this, gen]() {
    if (gen == m_generation)
      fail(504, QStringLiteral("WhatsApp Web did not answer in time."));
  });
  if (cmd.kind == LocalApi::ReadCommand::Kind::Chats)
    readChats();
  else if (cmd.before > 0) {
    m_page->runJavaScript(
        ChatNav::startHistoryScript(cmd.chat, cmd.limit, cmd.before));
    pollHistory();
  } else if (cmd.chat.isEmpty())
    pollMessages();
  else
    openChat();
}

void ChatReader::readChats() {
  const QString list = m_cmd.unreadOnly ? ChatNav::unreadDigestScript(m_cmd.limit)
                                        : ChatNav::listedChatsScript(m_cmd.limit);
  // The list scripts answer [] both for "nothing" and for "no chat list yet";
  // those are different answers to whoever asked.
  const QString js =
      QStringLiteral("(function(){if(!document.querySelector('#pane-side'))"
                     "return '';var r=(%1);return r;})()")
          .arg(list);
  const quint64 gen = m_generation;
  QPointer<ChatReader> self(this);
  m_page->runJavaScript(js, [self, gen](const QVariant &v) {
    if (!self || gen != self->m_generation)
      return;
    const QJsonDocument doc = QJsonDocument::fromJson(v.toString().toUtf8());
    if (!doc.isArray())
      return self->fail(503, QStringLiteral("WhatsApp Web is not ready: it is "
                                            "still loading or not linked."));
    QJsonArray chats;
    for (const QJsonValue &c : doc.array()) {
      const QJsonObject o = c.toObject();
      QJsonObject chat{{QStringLiteral("name"), o.value(QStringLiteral("name"))},
                       {QStringLiteral("unread"), o.value(QStringLiteral("count"))}};
      if (o.contains(QStringLiteral("preview")))
        chat.insert(QStringLiteral("preview"), o.value(QStringLiteral("preview")));
      chats.append(chat);
    }
    self->finish(200, QJsonDocument(QJsonObject{{QStringLiteral("chats"), chats}})
                          .toJson(QJsonDocument::Compact));
  });
}

void ChatReader::openChat() {
  // Already the open one: leave it alone instead of clicking it again.
  const quint64 gen = m_generation;
  QPointer<ChatReader> self(this);
  m_page->runJavaScript(
      ChatNav::readMessagesScript(m_cmd.limit), [self, gen](const QVariant &v) {
        if (!self || gen != self->m_generation || !self->m_page)
          return;
        const QJsonObject now =
            QJsonDocument::fromJson(v.toString().toUtf8()).object();
        if (now.value(QStringLiteral("chat")).toString() !=
            self->m_cmd.chat.simplified()) {
          self->m_opened = true;
          self->m_before = messagesOf(now);
          self->m_page->runJavaScript(
              ChatNav::openChatByNameScript(self->m_cmd.chat));
        }
        self->pollMessages();
      });
}

void ChatReader::pollMessages() {
  if (!m_page)
    return fail(503, QStringLiteral("No WhatsApp window is open."));
  const quint64 gen = m_generation;
  QPointer<ChatReader> self(this);
  m_page->runJavaScript(
      ChatNav::readMessagesScript(m_cmd.limit), [self, gen](const QVariant &v) {
        if (!self || gen != self->m_generation)
          return;
        const QString raw = v.toString();
        const QJsonObject answer = QJsonDocument::fromJson(raw.toUtf8()).object();
        const QString open = answer.value(QStringLiteral("chat")).toString();
        const LocalApi::ReadCommand &cmd = self->m_cmd;
        if (cmd.chat.isEmpty() && open.isEmpty())
          return self->fail(404, QStringLiteral("No chat is open in Whatly."));
        // Messages under the wrong name would be worse than none. The header can
        // change before the messages do, by an unknown time when the window is
        // hidden and its timers are throttled. So it takes the right name, two
        // equal polls, and messages that are not the previous chat's.
        const bool right = cmd.chat.isEmpty() || open == cmd.chat.simplified();
        const QByteArray messages = messagesOf(answer);
        const bool drawn =
            !self->m_opened ||
            (messages == "[]" ? self->m_clock.elapsed() > kEmptyGraceMs
                              : messages != self->m_before);
        if (right && drawn && raw == self->m_previous)
          return self->finish(200, raw.toUtf8());
        self->m_previous = right ? raw : QString();
        if (self->m_clock.elapsed() > kOpenTimeoutMs)
          return self->fail(
              404, right ? QStringLiteral("The chat did not finish loading.")
                         : QStringLiteral("No chat with exactly that name is "
                                          "loaded in the chat list."));
        QTimer::singleShot(kPollMs, self, [self, gen]() {
          if (self && gen == self->m_generation)
            self->pollMessages();
        });
      });
}

void ChatReader::pollHistory() {
  if (!m_page)
    return fail(503, QStringLiteral("No WhatsApp window is open."));
  const quint64 gen = m_generation;
  QPointer<ChatReader> self(this);
  m_page->runJavaScript(
      ChatNav::historyResultScript(), [self, gen](const QVariant &v) {
        if (!self || gen != self->m_generation)
          return;
        const QByteArray raw = v.toString().toUtf8();
        if (!raw.isEmpty()) {
          const QString error = QJsonDocument::fromJson(raw)
                                    .object()
                                    .value(QStringLiteral("error"))
                                    .toString();
          return error.isEmpty() ? self->finish(200, raw)
                                 : self->fail(404, error);
        }
        QTimer::singleShot(kPollMs, self, [self, gen]() {
          if (self && gen == self->m_generation)
            self->pollHistory();
        });
      });
}

void ChatReader::finish(int status, const QByteArray &json) {
  ++m_generation;
  const LocalApi::ReadReply reply = std::exchange(m_reply, nullptr);
  if (reply)
    reply(status, json);
}

void ChatReader::fail(int status, const QString &message) {
  finish(status, LocalApi::jsonField(QStringLiteral("error"), message));
}
