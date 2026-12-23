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
// which decides whether reading is allowed. Read-only: there is no tool to send.
//
// Limits, risks and the disclaimer are documented in docs/MCP.md.
namespace Mcp {

struct HttpResult {
  int status = 0; // 0 = Whatly could not be reached
  QByteArray body;
};
// Performs GET <path> against the local API. Injected so tests need no socket.
using Transport = std::function<HttpResult(const QString &path)>;

QJsonArray tools();

// The local API path for a tool call, or "" with *error filled when the tool is
// unknown or its arguments are wrong.
QString pathForTool(const QString &name, const QJsonObject &args,
                    QString *error);

// One JSON-RPC message in, the reply out (no trailing newline). Empty for a
// notification, which must not be answered.
QByteArray handleMessage(const QByteArray &line, const Transport &transport);

// Blocking loop over stdin/stdout until the client closes stdin. Needs a
// QCoreApplication, and the application/organisation names already set.
int runStdio();

} // namespace Mcp

#endif // MCPSERVER_H
