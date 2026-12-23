#ifndef MCPSERVER_H
#define MCPSERVER_H

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <functional>

// `whatly --mcp`: a Model Context Protocol server over stdio, so an AI client
// can read chats from the running Whatly. It holds no session of its own: each
// tool call becomes one request to that instance's loopback API (see localapi.h),
// which decides what is allowed. It cannot send: it can only propose a message,
// which the running Whatly shows to the user to accept or refuse.
//
// Limits, risks and the disclaimer are documented in docs/MCP.md.
namespace Mcp {

struct HttpResult {
  int status = 0; // 0 = Whatly could not be reached
  QByteArray body;
};
struct HttpCall {
  QString path;    // empty = no valid call
  QByteArray body; // POSTed when set; otherwise the call is a GET
};
// Performs the call against the local API. Injected so tests need no socket.
using Transport = std::function<HttpResult(const HttpCall &)>;

QJsonArray tools();

// The local API call for a tool, or an empty path with *error filled when the
// tool is unknown or its arguments are wrong.
HttpCall callForTool(const QString &name, const QJsonObject &args,
                     QString *error);

// One JSON-RPC message in, the reply out (no trailing newline). Empty for a
// notification, which must not be answered.
QByteArray handleMessage(const QByteArray &line, const Transport &transport);

// Blocking loop over stdin/stdout until the client closes stdin. Needs a
// QCoreApplication, and the application/organisation names already set.
int runStdio();

} // namespace Mcp

#endif // MCPSERVER_H
