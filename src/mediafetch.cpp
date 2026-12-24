#include "mediafetch.h"
#include "portable.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

namespace MediaFetch {

static QString js(const QString &s) {
  const QString a = QString::fromUtf8(
      QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact));
  return a.mid(1, a.size() - 2);
}

QString jsFunction() {
  return QStringLiteral(R"JS(
function whatlyFetch(m) {
  var stop = new AbortController(), timer;
  var quiet = { addAnnotations: function () { return quiet; },
                addPoint: function () { return quiet; } };
  var late = new Promise(function (ok, no) {
    timer = setTimeout(function () { stop.abort(); no(new Error('timeout')); }, 120000);
  });
  var get = (async function () {
    if (!m || !m.directPath || !m.mediaKey || m.size > 200e6) throw new Error('no file');
    var bytes = await window.require('WAWebDownloadManager').downloadManager
      .downloadAndMaybeDecrypt({
        directPath: m.directPath, encFilehash: m.encFilehash, filehash: m.filehash,
        mediaKey: m.mediaKey, mediaKeyTimestamp: m.mediaKeyTimestamp, type: m.type,
        signal: stop.signal, downloadQpl: quiet });
    var url = await new Promise(function (ok, no) {
      var r = new FileReader();
      r.onload = function () { ok(r.result); };
      r.onerror = no;
      r.readAsDataURL(new Blob([bytes]));
    });
    return url.slice(url.indexOf(',') + 1);
  })();
  return Promise.race([get, late]).finally(function () { clearTimeout(timer); });
}
)JS");
}

// The message a row of the conversation stands for.
QString findFunction() {
  return QStringLiteral(R"JS(
function whatlyMessage(id) {
  try {
    var chats = window.require('WAWebChatCollection').ChatCollection.getModelsArray();
    for (var i = 0; i < chats.length; i++) {
      var m = chats[i].msgs.getModelsArray().filter(function (m) {
        return m.id && (m.id._serialized === id || m.id.id === id);
      })[0];
      if (m) return m;
    }
  } catch (e) {}
  return null;
}
)JS");
}

QString offerScript() {
  const auto tr = [](const char *s) {
    return js(QCoreApplication::translate("MediaFetch", s));
  };
  return QStringLiteral(R"JS(
(function () {
  if (window.__whatlyVideo) return;
  window.__whatlyVideo = true;
  %1
  var TEXT = %2, OPEN = %3, CLOSE = %4, WAIT = %5;
  var plays = !!document.createElement('video')
    .canPlayType('video/mp4; codecs="avc1.42E01E"');
  var clicked = null, at = 0;
  function offer(id) {
    var old = document.getElementById('whatly-open-video');
    if (old) old.remove();
    var bar = document.createElement('div');
    bar.id = 'whatly-open-video';
    bar.setAttribute('role', 'alert');
    bar.style.cssText = 'position:fixed;left:50%;bottom:32px;transform:translateX(-50%);' +
      'z-index:2147483647;display:flex;gap:12px;align-items:center;max-width:90vw;' +
      'padding:12px 16px;border-radius:8px;background:#202c33;color:#fff;font-size:14px;' +
      'box-shadow:0 2px 12px rgba(0,0,0,.4)';
    var text = document.createElement('span');
    text.textContent = TEXT;
    text.dir = 'auto';
    var open = document.createElement('button');
    open.textContent = OPEN;
    open.style.cssText = 'padding:8px 14px;border:0;border-radius:6px;background:#00a884;' +
      'color:#0b141a;font:inherit;font-weight:600;cursor:pointer';
    open.onclick = function () {
      open.disabled = true;
      open.textContent = WAIT;
      console.log('WHATLY_OPEN_VIDEO ' + id);
    };
    var close = document.createElement('button');
    close.textContent = '\u00d7';
    close.setAttribute('aria-label', CLOSE);
    close.style.cssText = 'padding:4px 8px;border:0;background:none;color:inherit;' +
      'font-size:20px;cursor:pointer';
    close.onclick = function () { bar.remove(); };
    bar.append(text, open, close);
    document.body.appendChild(bar);
  }
  document.addEventListener('click', function (e) {
    var t = e.target;
    if (t && t.closest && t.closest('#whatly-open-video')) return;
    var row = t && t.closest && t.closest('[data-id]');
    var id = row && row.getAttribute('data-id');
    var m = id && whatlyMessage(id);
    // Any other click, such as "next" in the viewer, may lead to another video.
    clicked = m && (m.type === 'video' || m.type === 'ptv') && m.directPath ? id : null;
    at = Date.now();
    // Without the codec WhatsApp may not even try, so there is no error to see.
    if (clicked && !plays) offer(clicked);
  }, true);
  document.addEventListener('keydown', function () { clicked = null; }, true);
  document.addEventListener('error', function (e) {
    var v = e.target;
    if (!v || v.tagName !== 'VIDEO' || !v.error || v.error.code < 3) return;
    if (clicked && Date.now() - at < 20000) offer(clicked);
  }, true);
})();
)JS")
      .arg(findFunction(), tr("This video cannot be played here."),
           tr("Open with the system player"), tr("Close"), tr("Opening…"));
}

QString closeOfferScript() {
  return QStringLiteral("(function () { var b = document.getElementById("
                        "'whatly-open-video'); if (b) b.remove(); })();");
}

QString videoScript(const QString &messageId) {
  return QStringLiteral(R"JS(
(function () {
  %1 %2
  var out = window.__whatlyVideoFile = { data: '' };
  var m = whatlyMessage(%3);
  whatlyFetch(m && (m.type === 'video' || m.type === 'ptv') ? m : null)
    .then(function (d) { out.data = (m.mimetype || 'video/mp4').split(';')[0] + ',' + d; })
    .catch(function () { out.data = '!'; });
})();
)JS")
      .arg(findFunction(), jsFunction(), js(messageId));
}

QString takeVideoScript() {
  return QStringLiteral(R"JS(
(function () {
  var f = window.__whatlyVideoFile;
  if (!f) return '!';
  if (f.data) window.__whatlyVideoFile = null;
  return f.data;
})();
)JS");
}

// Not the system's temporary folder: in a snap that one is private, and the
// player, which runs outside, would find nothing there.
static QString folder() {
  return Portable::location(QStandardPaths::CacheLocation) +
         QStringLiteral("/videos");
}

QString saveVideo(const QString &answer) {
  const int comma = answer.indexOf(QLatin1Char(','));
  const QByteArray data =
      QByteArray::fromBase64(QStringView(answer).mid(comma + 1).toLatin1());
  if (comma < 0 || data.isEmpty())
    return QString();
  const QString mime = answer.left(comma);
  const QString ext = mime == QLatin1String("video/webm")        ? ".webm"
                      : mime == QLatin1String("video/3gpp")      ? ".3gp"
                      : mime == QLatin1String("video/quicktime") ? ".mov"
                                                                 : ".mp4";
  QDir dir(folder());
  if (!dir.mkpath(QStringLiteral(".")))
    return QString();
  // An hour is enough for a player to be done with the earlier ones.
  const auto old = dir.entryInfoList(QDir::Files);
  for (const QFileInfo &f : old)
    if (f.lastModified().secsTo(QDateTime::currentDateTime()) > 3600)
      QFile::remove(f.filePath());
  QSaveFile f(dir.filePath(QStringLiteral("whatly-") +
                           QUuid::createUuid().toString(QUuid::Id128).left(12) + ext));
  if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit())
    return QString();
  QFile::setPermissions(f.fileName(), QFile::ReadOwner | QFile::WriteOwner);
  return f.fileName();
}

void removeSavedVideos() { QDir(folder()).removeRecursively(); }

} // namespace MediaFetch
