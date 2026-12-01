#include "common.h"

#include "trayicon.h"

#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>

// Define global variables here to avoid multiple definition errors.
// NOTE: this is only a fallback. At startup WebEngineProfileManager overrides
// defaultUserAgentStr with the engine's own UA (stripped of the QtWebEngine
// token) so the reported Chrome version always matches the installed Chromium
// and auto-updates on Qt WebEngine upgrades.
QString defaultUserAgentStr = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/130.0.0.0 Safari/537.36";

const QString whatsAppOrigin = QStringLiteral("https://web.whatsapp.com");

// The application id: the name of the installed .desktop file and icon
// (net.shakaran.whatly). Notification icons, the desktop-file name and launcher
// entries all key off it, so it lives in one place.
const QString kAppId = QStringLiteral("net.shakaran.whatly");

// The core identity strings, in one place because they are reused across the
// QSettings stores (including the machine-wide ones read before QApplication
// exists), the desktop integration and the About box. These are plain globals so
// they are usable before main(), like the literals they replace.
const QString kAppName = QStringLiteral("whatly");        // QSettings/app name
const QString kAppDisplayName = QStringLiteral("Whatly"); // shown to the user
const QString kOrgName = QStringLiteral("shakaran");
const QString kOrgDomain = QStringLiteral("net.shakaran");

int defaultAppAutoLockDuration = 30;
bool defaultAppAutoLock = false;
double defaultZoomFactorMaximized = 1.00;

QIcon themeIcon(const QString& name, const QString& fallback) {
  return QIcon::fromTheme(name, QIcon(fallback));
}

// The application/window icon. It asks the icon theme for kAppId
// (net.shakaran.whatly) — the name every hicolor size and the scalable SVG are
// installed under — so a panel or task bar scaling it stays sharp. The previous
// lookup asked for "whatly", which nothing is installed as, so it always fell
// through to a single 64px raster and blurred when scaled up (issue #105). The
// fallback here is itself a multi-size QIcon, for a run from the build tree
// where nothing is installed in a theme.
QIcon appWindowIcon() {
  QIcon fallback;
  // The scalable SVG so the window icon stays crisp at any size the compositor
  // asks for (Wayland's xdg-toplevel-icon in Qt 6.9+, HiDPI panels), even when
  // the icon theme has no net.shakaran.whatly entry to prefer — a portable
  // AppImage that was never installed is the case that stays blurry otherwise
  // (#112). The exact-size rasters below are used where they match.
  fallback.addFile(QStringLiteral(":/icons/app/icon.svg"));
  for (const char *s : {"16", "32", "48", "64", "128", "256", "512"})
    fallback.addFile(
        QStringLiteral(":/icons/app/icon-%1.png").arg(QLatin1String(s)));
  return QIcon::fromTheme(kAppId, fallback);
}

QIcon appWindowIconWithBadge(int notificationCount) {
  if (notificationCount <= 0)
    return appWindowIcon();

  const QIcon appIcon = appWindowIcon();
  QIcon out;
  // A titlebar and, especially, a HiDPI panel draw the window icon much larger
  // than the tray does, so compose the badge over the high-resolution app icon
  // at these sizes rather than over the 64px tray artwork the account window
  // used to borrow (#112). QIcon then hands the compositor whichever size it
  // asks for from real pixels.
  for (const int size : {32, 48, 64, 128, 256}) {
    const QImage base = appIcon.pixmap(size, size).toImage();
    out.addPixmap(QPixmap::fromImage(
        TrayIcon::composeBadgeOverBase(base, notificationCount, size)));
  }
  return out;
}

bool isInAppPopupUrl(const QUrl &url) {
  return url.isValid() && url.host() == QLatin1String("web.whatsapp.com");
}

QString trayTooltipText(const UnreadBreakdown &unread) {
  QStringList lines;
  lines << kAppDisplayName;

  // The tooltip always tells the real total — muted and not — whatever the badge
  // is set to count. chats/messages already include the muted ones when
  // mutedInTotal is set (the default); when it is not, the muted set is disjoint
  // and kept off the badge, so add it back here. Without this the split below
  // subtracted a disjoint set and could read "-7 in 1 chat that is not muted".
  const int totalChats =
      unread.mutedInTotal ? unread.chats : unread.chats + unread.mutedChats;
  const int totalMessages = unread.mutedInTotal
                                ? unread.messages
                                : unread.messages + unread.mutedMessages;

  if (totalChats <= 0) {
    lines << QObject::tr("Nothing unread");
    return lines.join(QLatin1Char('\n'));
  }

  // Singular and plural spelled out rather than left to %n: %n picks a plural form
  // only once a translation is loaded, so the source language — the one an English
  // desktop reads — would say "1 chats".
  //
  // The whole of it first.
  if (totalMessages == 1 && totalChats == 1)
    lines << QObject::tr("1 unread message in 1 chat");
  else if (totalMessages == 1)
    lines << QObject::tr("1 unread message in %1 chats").arg(totalChats);
  else if (totalChats == 1)
    lines << QObject::tr("%1 unread messages in 1 chat").arg(totalMessages);
  else
    lines << QObject::tr("%1 unread messages in %2 chats")
                 .arg(totalMessages)
                 .arg(totalChats);

  // Then the split, which is the point of a tooltip: a hundred messages waiting in
  // muted chats and three in the rest is a different morning from the other way
  // round, and the badge cannot tell the two apart. Computed off the real total,
  // so the "not muted" remainder is the same whether or not muted is on the badge.
  if (unread.mutedKnown && unread.mutedChats > 0) {
    lines << (unread.mutedChats == 1
                  ? QObject::tr("%1 in 1 muted chat").arg(unread.mutedMessages)
                  : QObject::tr("%1 in %2 muted chats")
                        .arg(unread.mutedMessages)
                        .arg(unread.mutedChats));
    const int otherChats = totalChats - unread.mutedChats;
    const int otherMessages = totalMessages - unread.mutedMessages;
    if (otherChats == 1)
      lines << QObject::tr("%1 in 1 chat that is not muted").arg(otherMessages);
    else if (otherChats > 1)
      lines << QObject::tr("%1 in %2 chats that are not muted")
                   .arg(otherMessages)
                   .arg(otherChats);
  }
  return lines.join(QLatin1Char('\n'));
}

QString accountTabTooltipText(const QString &version, const QString &token) {
  QStringList lines;
  if (!version.isEmpty())
    lines << QObject::tr("WhatsApp Web %1").arg(version);
  if (!token.isEmpty())
    lines << QObject::tr("Build token: %1").arg(token);
  return lines.join(QLatin1Char('\n'));
}

int chromeMajorVersion(const QString &userAgent) {
  static const QRegularExpression chrome(QStringLiteral("\\bChrome/(\\d+)"));
  const QRegularExpressionMatch m = chrome.match(userAgent);
  return m.hasMatch() ? m.captured(1).toInt() : 0;
}

QString capChromeVersion(const QString &userAgent, int maxMajor) {
  static const QRegularExpression chrome(
      QStringLiteral("\\bChrome/(\\d+)(?:\\.\\d+)*"));
  const QRegularExpressionMatch m = chrome.match(userAgent);
  if (!m.hasMatch() || m.captured(1).toInt() <= maxMajor)
    return userAgent;
  QString capped = userAgent;
  return capped.replace(m.capturedStart(), m.capturedLength(),
                        QStringLiteral("Chrome/%1.0.0.0").arg(maxMajor));
}

QString inviteCodeFromUrl(const QString &url) {
  const QString u = url.trimmed();
  // A web invite link: https://chat.whatsapp.com/<code> (older links carry an
  // extra /invite/ segment). Checked first so it wins regardless of scheme.
  static const QRegularExpression web(
      QStringLiteral("chat\\.whatsapp\\.com/(?:invite/)?([A-Za-z0-9._-]+)"));
  QRegularExpressionMatch m = web.match(u);
  if (m.hasMatch())
    return m.captured(1);
  // The deep link the x-scheme-handler delivers: whatsapp://chat?code=<code>
  // or whatly://chat?code=<code>. Scoped to the "chat" action so a send
  // request can never be mistaken for an invite.
  if (u.startsWith(QLatin1String("whatsapp://chat"), Qt::CaseInsensitive) ||
      u.startsWith(QLatin1String("whatly://chat"), Qt::CaseInsensitive)) {
    static const QRegularExpression codeParam(
        QStringLiteral("[?&]code=([A-Za-z0-9._-]+)"));
    m = codeParam.match(u);
    if (m.hasMatch())
      return m.captured(1);
  }
  return QString();
}

DeepLinkAction parseDeepLink(const QString &rawUrl) {
  DeepLinkAction action;
  const QString u = rawUrl.trimmed();
  if (u.isEmpty())
    return action;

  const QString invite = inviteCodeFromUrl(u);
  if (!invite.isEmpty()) {
    action.type = DeepLinkAction::Invite;
    action.inviteCode = invite;
    return action;
  }

  const QUrl url(u);
  if (!url.isValid())
    return action;

  const QString scheme = url.scheme().toLower();
  const QString host = url.host().toLower();
  const QString path = url.path();
  const QUrlQuery query(url);

  const bool isAppScheme =
      (scheme == QLatin1String("whatsapp") || scheme == QLatin1String("whatly"));
  const bool isApiHost =
      (scheme == QLatin1String("https") || scheme == QLatin1String("http")) &&
      (host == QLatin1String("api.whatsapp.com") ||
       host == QLatin1String("wa.me"));

  if (isAppScheme) {
    // whatsapp://send?phone=...&text=... (Qt parses "send" as host)
    if (host == QLatin1String("send") ||
        path.startsWith(QLatin1String("/send"), Qt::CaseInsensitive)) {
      action.type = DeepLinkAction::Send;
      action.phone = query.queryItemValue(QStringLiteral("phone"),
                                          QUrl::FullyDecoded);
      action.text = query.queryItemValue(QStringLiteral("text"),
                                         QUrl::FullyDecoded);
    }
    return action;
  }

  if (!isApiHost)
    return action;

  if (host == QLatin1String("api.whatsapp.com")) {
    if (path.startsWith(QLatin1String("/send"), Qt::CaseInsensitive)) {
      action.type = DeepLinkAction::Send;
      action.phone = query.queryItemValue(QStringLiteral("phone"),
                                          QUrl::FullyDecoded);
      action.text = query.queryItemValue(QStringLiteral("text"),
                                         QUrl::FullyDecoded);
    }
    return action;
  }

  // wa.me/<phone>?text=... or wa.me/send?phone=...&text=...
  const QString seg = path.mid(1).section(QLatin1Char('/'), 0, 0).trimmed();
  if (seg.compare(QLatin1String("send"), Qt::CaseInsensitive) == 0) {
    action.type = DeepLinkAction::Send;
    action.phone = query.queryItemValue(QStringLiteral("phone"),
                                        QUrl::FullyDecoded);
    action.text = query.queryItemValue(QStringLiteral("text"),
                                       QUrl::FullyDecoded);
    return action;
  }
  static const QRegularExpression phonePath(QStringLiteral("^\\+?\\d{4,20}$"));
  if (phonePath.match(seg).hasMatch()) {
    action.type = DeepLinkAction::Send;
    action.phone = seg;
    action.text = query.queryItemValue(QStringLiteral("text"),
                                       QUrl::FullyDecoded);
  }
  return action;
}
