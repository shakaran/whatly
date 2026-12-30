#ifndef LOCALAPI_H
#define LOCALAPI_H

#include "messaging.h"

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class QTcpServer;
class QTcpSocket;

// A tiny local HTTP endpoint that lets other programs on the same machine send
// a message through the running Whatly instance — the scriptable counterpart of
// `whatly --send`, but callable over HTTP (e.g. from a cron job, a home-server
// automation or another language). It binds to the loopback interface only and
// every request must carry a bearer token the user sets, so it is not reachable
// from the network and off by default.
//
// The request parsing, authorisation and JSON→SendCommand mapping are pure
// functions (unit-tested); the socket glue lives in LocalApiServer.
namespace LocalApi {

// ── Per-account configuration ──────────────────────────────────────────────
bool isEnabled();
void setEnabled(bool on);
int port();                 // default kDefaultPort if unset
void setPort(int port);
QString token();            // the bearer token; empty means "not configured"
void setToken(const QString &token);
bool isConfigured();        // enabled AND a non-empty token is set
// Reading chats is a separate permission, off by default: a token handed to a
// script that sends messages must not also open the conversations to it.
bool isReadEnabled();
void setReadEnabled(bool on);
// Allow reading, plus what it needs to work: the API on, and a random token if
// none is set yet.
void enableReading();
// Proposing messages is a third permission, also off by default. It never sends
// by itself: the user is shown each message and has to accept it. (POST /send,
// for the user's own scripts, does send without asking.)
bool isProposeEnabled();
void setProposeEnabled(bool on);
void enableProposing();

// Being told about each message as it arrives (GET /events) is a fourth one.
bool isEventsEnabled();
void setEventsEnabled(bool on);
void enableEvents();

constexpr int kMaxEventStreams = 8;
constexpr int kDefaultChats = 40;
constexpr int kMaxChats = 100;
constexpr int kDefaultMessages = 30;
constexpr int kMaxMessages = 200;

constexpr int kMaxProposalChars = 4096;

constexpr int kDefaultPort = 8590;
// The server only ever listens here: a local API must not be exposed to the
// network, and loopback keeps it that way regardless of the port.
QString bindAddress();      // "127.0.0.1"

// ── Pure request/response helpers (unit-tested) ─────────────────────────────
struct Request {
  QString method;                    // upper-case, e.g. "POST"
  QString path;                      // e.g. "/send"
  QMap<QString, QString> headers;    // header names lower-cased
  QByteArray body;
  bool headersComplete = false;      // the blank line after the headers was seen
  bool bodyComplete = false;         // body length matches Content-Length
};

// Parse an accumulated request buffer. Tolerant of partial input: the *Complete
// flags say whether more bytes are still needed. A request with no
// Content-Length is treated as bodyComplete once the headers are in.
Request parseRequest(const QByteArray &raw);

// The Authorization header must be exactly "Bearer <token>" (token compared in
// full). An empty token never authorises anything.
bool authorized(const Request &req, const QString &token);

// Map the JSON body of POST /send to a SendCommand. Recognised fields:
//   "to"       (required) recipient, exactly as `--to` accepts it
//   "message"  the text / caption
//   "file"     absolute path to an attachment (optional)
//   "backend"  "web" (default) or "cloud"
// Returns false and fills *error on malformed JSON, a missing "to", or an
// unknown backend.
bool parseSendBody(const QByteArray &body, Messaging::SendCommand *out,
                   QString *error);

// A read request: GET /chats?limit=N[&unread=1] or GET /messages?limit=N[&chat=X
// [&before=T]].
struct ReadCommand {
  enum class Kind { Chats, Messages };
  Kind kind = Kind::Chats;
  int limit = 0;
  bool unreadOnly = false;
  QString chat; // exact chat name; empty = the conversation already open
  // Unix seconds: only messages older than this, from the chat's history and
  // without opening it. 0 = the latest ones, from the screen. Needs `chat`.
  qint64 before = 0;
};
using ReadReply = std::function<void(int status, const QByteArray &json)>;
using ReadHandler = std::function<void(const ReadCommand &, const ReadReply &)>;
bool isReadPath(const QString &path);
// Returns false and fills *error on an invalid limit or an empty chat name.
bool parseReadPath(const QString &path, ReadCommand *out, QString *error);

// POST /proposals: {"chat": exact name, "text": what to send}.
struct ProposeCommand {
  QString chat;
  QString text;
};
using ProposeHandler =
    std::function<void(const ProposeCommand &, const ReadReply &)>;
bool parseProposal(const QByteArray &body, ProposeCommand *out, QString *error);

// Build an HTTP/1.1 response with the given body, content type and
// Connection: close. Defaults to JSON.
QByteArray buildResponse(int status, const QByteArray &body,
                         const QByteArray &contentType = "application/json");
// One server-sent event: "event: message", its id and the object as data.
QByteArray eventFrame(const QJsonObject &message);
// A one-field JSON object, e.g. jsonField("error","bad token") -> {"error":"…"}.
QByteArray jsonField(const QString &key, const QString &value);

} // namespace LocalApi

// The socket server. Lives on the GUI thread; a valid POST /send emits
// sendRequested() (the window performs the send) and the caller gets a 202.
class LocalApiServer : public QObject {
  Q_OBJECT
public:
  explicit LocalApiServer(QObject *parent = nullptr);

  // Start listening per the stored settings. Returns false (and fills *error)
  // if the API is not configured or the port cannot be bound. Restarting an
  // already-listening server stops it first.
  bool start(QString *error = nullptr);
  void stop();
  bool isListening() const;
  int listeningPort() const;
  // Who answers the read requests; only called when reading is allowed.
  void setReadHandler(const LocalApi::ReadHandler &handler) {
    m_readHandler = handler;
  }
  // Who shows a proposed message to the user; only called when that is allowed.
  void setProposeHandler(const LocalApi::ProposeHandler &handler) {
    m_proposeHandler = handler;
  }
  // Asked before a GET /events is accepted, for the app lock.
  void setEventsAllowed(const std::function<bool()> &allowed) {
    m_eventsAllowed = allowed;
  }
  // Hand a message to every open GET /events.
  void publishMessage(const QJsonObject &message);
  void closeEventStreams();

signals:
  // A well-formed, authorised send request. The receiver performs the actual
  // send (web through the page, cloud through the Cloud API).
  void sendRequested(const Messaging::SendCommand &cmd);
  // An incoming text message delivered by a Cloud API webhook (POST /webhook).
  // `from` is the sender's number. The receiver evaluates the auto-reply rules
  // and may reply through the Cloud API.
  void webhookMessageReceived(const QString &from, const QString &text);

private:
  void onNewConnection();
  void serviceRequest(QTcpSocket *sock, const LocalApi::Request &req);

  QTcpServer *m_server = nullptr;
  LocalApi::ReadHandler m_readHandler;
  LocalApi::ProposeHandler m_proposeHandler;
  std::function<bool()> m_eventsAllowed;
  QList<QPointer<QTcpSocket>> m_streams; // the open GET /events
  void writeToStreams(const QByteArray &bytes);
};

#endif // LOCALAPI_H
