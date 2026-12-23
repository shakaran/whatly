#include "typingprobe.h"

#include <QJsonDocument>
#include <QJsonObject>

namespace TypingProbe {

static QString g_remembered;

QString script() {
  return QStringLiteral(R"JS(
(function () {
  if (window.__whatlyTyping) { window.__whatlyTyping.on = true; return; }
  var W = window.__whatlyTyping = { on: true, n: 0, busySum: 0, busyMax: 0,
                                    max: 0, over100: 0, last: [] };
  function editable(e) {
    return e && (e.isContentEditable || /^(INPUT|TEXTAREA)$/.test(e.tagName));
  }
  document.addEventListener('keydown', function (ev) {
    if (!W.on || ev.ctrlKey || ev.metaKey || ev.altKey || !editable(ev.target)) return;
    // Something that writes or deletes; 'Process' is an input method.
    if (ev.key.length !== 1 && ev.key !== 'Backspace' && ev.key !== 'Process') return;
    var pressed = ev.timeStamp;
    var busy = performance.now() - pressed;   // the page was doing something else
    requestAnimationFrame(function () {
      // A message is handled after the frame has been drawn.
      var c = new MessageChannel();
      c.port1.onmessage = function () {
        var total = performance.now() - pressed;
        // Hidden pages draw no frames; that is not a slow key.
        if (document.hidden || total > 10000) return;
        W.n++;
        W.busySum += busy;
        W.busyMax = Math.max(W.busyMax, busy);
        W.max = Math.max(W.max, total);
        if (total > 100) W.over100++;
        W.last.push(Math.round(total));
        if (W.last.length > 500) W.last.shift();
      };
      c.port2.postMessage(0);
    });
  }, { capture: true, passive: true });
})();
)JS");
}

QString stopScript() {
  return QStringLiteral(
      "if (window.__whatlyTyping) window.__whatlyTyping.on = false;");
}

QString readbackScript() {
  return QStringLiteral(R"JS(
(function () {
  var W = window.__whatlyTyping;
  if (!W || !W.n) return '';
  var s = W.last.slice().sort(function (a, b) { return a - b; });
  function at(p) { return s[Math.min(s.length - 1, Math.floor(s.length * p))]; }
  return JSON.stringify({ keys: W.n, medianMs: at(0.5), p95Ms: at(0.95),
    maxMs: Math.round(W.max), over100ms: W.over100,
    busyAvgMs: Math.round(W.busySum / W.n), busyMaxMs: Math.round(W.busyMax) });
})();
)JS");
}

QString describe(const QString &json) {
  const QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
  if (o.value("keys").toInt() <= 0)
    return QString();
  const auto n = [&o](const char *key) {
    return QString::number(o.value(QLatin1String(key)).toInt());
  };
  return QStringLiteral("%1 keys, median %2 ms, 95% under %3 ms, worst %4 ms, "
                        "over 100 ms: %5, page busy before the key: average %6 ms, "
                        "worst %7 ms")
      .arg(n("keys"), n("medianMs"), n("p95Ms"), n("maxMs"), n("over100ms"),
           n("busyAvgMs"), n("busyMaxMs"));
}

void remember(const QString &json) { g_remembered = describe(json); }
QString remembered() { return g_remembered; }

} // namespace TypingProbe
