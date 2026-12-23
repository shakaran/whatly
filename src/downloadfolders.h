#ifndef DOWNLOADFOLDERS_H
#define DOWNLOADFOLDERS_H

#include <QString>

// Which folder, inside the download folder, a file goes to.
namespace DownloadFolders {

enum class Layout { Single, ByChat, ByType };

Layout layout();
void setLayout(Layout layout);

// A folder name, or "" for the download folder itself (also when the chat is not
// known).
QString subfolder(Layout layout, const QString &chat, const QString &mime);

} // namespace DownloadFolders

#endif // DOWNLOADFOLDERS_H
