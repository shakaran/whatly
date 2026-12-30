#ifndef CHATNAV_H
#define CHATNAV_H

#include <QString>

// Small JavaScript builders for navigating WhatsApp Web's chat list from the
// Qt side. Kept free of any WebEngine dependency so they can be unit tested; the
// runtime behaviour is verified live (WhatsApp Web's DOM is obfuscated and
// virtualised). Idea #3: recent unread chats in the tray menu.
namespace ChatNav {

// JS that returns a JSON array of the currently-listed unread chats, most recent
// first, capped at `limit`: [{"name": "...", "count": N}]. Unread is detected by
// the numeric count pill on the row, which is locale-independent.
QString unreadChatsScript(int limit);

// JS that returns a JSON array of the currently-listed chats (both read and
// unread), most recent first, capped at `limit`: [{"name": "...", "count": N}].
// Used to populate the command palette chat quick-switcher.
QString listedChatsScript(int limit);

// JS that returns a JSON array of the currently-listed unread chats with a short
// preview of their latest message, most recent first, capped at `limit`:
// [{"name": "...", "count": N, "preview": "..."}]. Same locale-independent badge
// detection as unreadChatsScript; the preview is the row's own text minus the
// name, so it needs no obfuscated class. Feeds the AI "unread digest" (idea #5).
QString unreadDigestScript(int limit);

// JS that answers how much is unread, as JSON: {"chats": N, "messages": M}.
//
// It reads WhatsApp Web's own IndexedDB (`model-storage`, store `chat`) rather
// than the chat list, because the list is virtualised: a session with 592 chats
// keeps about 66 of them in the DOM, so counting rows answers "unread among the
// ones currently drawn" and changes as the list is scrolled. The database holds
// every chat whatever is on screen.
//
// Archived chats are left out — they are the ones deliberately put away, and
// they are not in the list the count sits beside. Muted ones are counted: they
// still carry a badge in that list, and a count that disagreed with what the
// user can see would be the bug this replaces.
//
// Falls back to counting the drawn rows if the database is not readable, which
// is the honest degradation: WhatsApp's schema is theirs to change.
// `includeMuted` and `includeArchived` are the user's answers to what the badge
// should count; the list fallback cannot honour either, since a drawn row says
// nothing about muting and the archived pile is not in that list at all.
QString unreadSummaryScript(bool includeMuted, bool includeArchived);

// JS returning the title of the currently open conversation (the name in the
// #main header), or "" when no chat is open. Used to attach a reply reminder to
// the chat you are looking at (idea: snooze a chat).
QString currentChatNameScript();

// JS that returns the open conversation as JSON, newest `limit` text messages in
// reading order: {"chat":"...","messages":[{"from","time","text"}]}. `from` and
// `time` are as WhatsApp renders them, and empty when it renders none. Only what
// is currently drawn; media without text is left out. "chat" is "" when no
// conversation is open.
QString readMessagesScript(int limit);

// JS that starts reading the history of the chat called `name`, without opening
// it: the newest `limit` messages with text older than `before` (Unix seconds).
// It loads older ones as needed, for a few seconds at most; what it loaded stays,
// so asking again goes on from there. historyResultScript() returns '' while it
// runs, then {"chat","more","messages":[{"from","time","text","t"}]} or {"error"}.
// Messages sent in the same second are never split between two pages, so there
// can be a few more than `limit`.
QString startHistoryScript(const QString &name, int limit, qint64 before);
QString historyResultScript();

// JS that opens the chat whose row title matches `name` exactly, by dispatching
// the pointer/mouse sequence WhatsApp Web's list rows react to (a plain click is
// ignored). Returns "ok" / "not-found" / "no-pane". The name is JSON-escaped, so
// any characters are safe.
// With `id`, that chat is opened whatever else has the same name.
QString openChatByNameScript(const QString &name, const QString &id = QString());

// JS that marks a chat as read through WhatsApp Web's own action, without opening
// it and without waiting for the window to get focus. The chat is looked up by
// `id` when that is a WhatsApp id, otherwise by exact title. Returns "ok",
// "not-found" (also when two chats share the title) or "failed".
QString markReadScript(const QString &name, const QString &id);

// JS that puts the keyboard into WhatsApp Web's own chat-list search box and
// selects whatever is in it, so typing replaces it — what Ctrl+F does in a
// browser. WhatsApp Web itself binds no key for this: in a browser Ctrl+F is the
// browser's find bar, and Qt WebEngine has none, so the key did nothing at all.
// Returns "ok" / "not-found".
QString focusSearchScript();

} // namespace ChatNav

#endif // CHATNAV_H
