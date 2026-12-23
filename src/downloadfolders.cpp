#include "downloadfolders.h"
#include "chatexport.h"
#include "settingsmanager.h"

#include <QCoreApplication>

namespace DownloadFolders {

static const char kKey[] = "downloads/layout";

Layout layout() {
  const int v =
      SettingsManager::instance().settings().value(QLatin1String(kKey), 0).toInt();
  return v == 1 ? Layout::ByChat : v == 2 ? Layout::ByType : Layout::Single;
}

void setLayout(Layout l) {
  SettingsManager::instance().settings().setValue(QLatin1String(kKey), int(l));
}

QString subfolder(Layout l, const QString &chat, const QString &mime) {
  if (l == Layout::ByChat)
    return chat.trimmed().isEmpty() ? QString() : ChatExport::sanitizeFileName(chat);
  if (l == Layout::ByType) {
    if (mime.startsWith(QLatin1String("image/")))
      return QCoreApplication::translate("DownloadFolders", "Images");
    if (mime.startsWith(QLatin1String("video/")))
      return QCoreApplication::translate("DownloadFolders", "Videos");
    if (mime.startsWith(QLatin1String("audio/")))
      return QCoreApplication::translate("DownloadFolders", "Audio");
    return QCoreApplication::translate("DownloadFolders", "Documents");
  }
  return QString();
}

} // namespace DownloadFolders
