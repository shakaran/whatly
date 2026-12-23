#ifndef MESSAGEEVENTS_H
#define MESSAGEEVENTS_H

#include <QString>

// Tells Whatly about each message that arrives, for the local API's
// GET /events. It listens to WhatsApp Web's own message list, so it covers every
// chat and opens none.
namespace MessageEvents {

// JS that starts listening. Each message goes to PageBridge::messageArrived as
// JSON {"account","chat","chatId","group","from","id","time","type","text"}.
// Your own messages, status posts, channels and locked chats are left
// out. Safe to run again. Returns "ok", "waiting" (WhatsApp is still loading and
// it keeps trying) or "failed".
QString startScript(const QString &accountName);
QString stopScript();

} // namespace MessageEvents

#endif // MESSAGEEVENTS_H
