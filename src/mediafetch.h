#ifndef MEDIAFETCH_H
#define MEDIAFETCH_H

#include <QString>

// Gets a message's file through WhatsApp Web's own download, and offers to open a
// video in the system's player when this engine cannot play it: Qt's official
// builds have no H.264, which is what WhatsApp's videos use.
namespace MediaFetch {

// Printed by the page when the user presses the button; the message id follows.
inline constexpr QLatin1String kOpenVideo{"WHATLY_OPEN_VIDEO "};

// JS: function whatlyFetch(message) -> Promise of the file in base64.
QString jsFunction();
// JS: function whatlyMessage(id) -> the message, or null.
QString findFunction();

// Shows the button when a video the user clicked cannot be played.
QString offerScript();
QString closeOfferScript();

// Starts the download of a video message, and asks for it: "" while it runs, "!"
// if there is no file, otherwise "<mime>,<base64>".
QString videoScript(const QString &messageId);
QString takeVideoScript();

// Writes it where the player can read it and returns the path, or "". The name is
// ours and the extension one of a few: nothing the sender chose reaches the disk.
QString saveVideo(const QString &answer);
void removeSavedVideos();

} // namespace MediaFetch

#endif // MEDIAFETCH_H
