#include "linkcleaner.h"
#include "settingsmanager.h"

#include <QSet>
#include <QStringList>

namespace {
const QString kKey = QStringLiteral("privacy/cleanLinks");

bool isTracker(const QString &name, const QString &host) {
  static const QSet<QString> names{
      "fbclid",   "gclid",       "gclsrc",      "dclid",    "gbraid",
      "wbraid",   "msclkid",     "twclid",      "ttclid",   "yclid",
      "ysclid",   "igshid",      "igsh",        "mc_cid",   "mc_eid",
      "_hsenc",   "_hsmi",       "mkt_tok",     "vero_id",  "oly_anon_id",
      "oly_enc_id", "wickedid",  "rb_clickid",  "srsltid"};
  if (name.startsWith(QLatin1String("utm_")) || names.contains(name))
    return true;
  // "si" says who shared the link on these two, and can mean anything elsewhere.
  const auto on = [&host](const char *site) {
    const QLatin1String s(site);
    return host == s || host.endsWith(QLatin1Char('.') + s);
  };
  return name == QLatin1String("si") &&
         (on("youtube.com") || on("youtu.be") || on("spotify.com"));
}
} // namespace

namespace LinkCleaner {

bool isEnabled() {
  return SettingsManager::instance().settings().value(kKey, true).toBool();
}

void setEnabled(bool on) {
  SettingsManager::instance().settings().setValue(kKey, on);
}

QUrl clean(const QUrl &url) {
  if ((url.scheme() != QLatin1String("http") &&
       url.scheme() != QLatin1String("https")) ||
      !url.hasQuery())
    return url;
  const QString host = url.host().toLower();
  const QStringList parts = url.query(QUrl::FullyEncoded).split(QLatin1Char('&'));
  QStringList kept;
  for (const QString &part : parts)
    if (!isTracker(QUrl::fromPercentEncoding(
                       part.section(QLatin1Char('='), 0, 0).toUtf8())
                       .toLower(),
                   host))
      kept << part;
  if (kept.size() == parts.size())
    return url;
  QUrl out = url;
  // A null query also drops the "?".
  out.setQuery(kept.isEmpty() ? QString() : kept.join(QLatin1Char('&')),
               QUrl::StrictMode);
  return out.isValid() ? out : url;
}

} // namespace LinkCleaner
