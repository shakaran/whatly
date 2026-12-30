#include "waselectors.h"

#include <QJsonArray>

namespace {

constexpr int kConfirmAfter = 3;
QString g_summary;

// ASCII only: callers build their scripts with fromLatin1.
const char *const kPageObject = R"JS((function () {
  var one = function (s, root) { return (root || document).querySelector(s); };
  var many = function (s) { return [].slice.call(document.querySelectorAll(s)); };
  var wa = {};
  wa.vis = function (e) {
    var r = e.getBoundingClientRect();
    return r.width > 0 && r.height > 0;
  };
  wa.composer = function () {
    return one('footer [contenteditable="true"]')
      || one('div[data-tab="10"][contenteditable="true"]')
      || one('footer div[role="textbox"]');
  };
  wa.lastBox = function (any) {
    var b = many('footer div[contenteditable="true"][role="textbox"],'
      + 'div[contenteditable="true"][data-tab]');
    if (!any) b = b.filter(wa.vis);
    return b.length ? b[b.length - 1] : null;
  };
  // 'wds-ic-send-filled' on current WhatsApp Web; 'send' was the older name. The
  // labels are a last resort and only cover English and Spanish.
  wa.sendButton = function () {
    var icon = one('footer [data-icon="wds-ic-send-filled"]')
      || one('[data-icon="wds-ic-send-filled"]')
      || one('footer span[data-icon="send"]')
      || one('span[data-icon="send"]');
    if (icon) return icon.closest('button,[role="button"]') || icon;
    var c = many('button[aria-label],[role="button"][aria-label]').filter(function (x) {
      return /^(send|enviar)/i.test(x.getAttribute('aria-label') || '') && wa.vis(x);
    });
    return c.length ? c[c.length - 1] : null;
  };
  // The composer's Send lives in the chat <footer> and the preview's does not,
  // whatever the file type; the crop icon, for one, only makes sense for images.
  // The icon check stays as a fallback for a preview drawn inside the footer.
  wa.previewSendButton = function () {
    var found = many('[data-icon="wds-ic-send-filled"], span[data-icon="send"],'
      + 'button[aria-label], [role="button"][aria-label]').filter(function (x) {
        if (x.closest('footer') || !wa.vis(x)) return false;
        return x.hasAttribute('data-icon')
          || /^(send|enviar)( \d.*)?$/i.test((x.getAttribute('aria-label') || '').trim());
      });
    if (found.length)
      return found[0].closest('button,[role="button"]') || found[0];
    return one('[data-icon="scissors"], [data-icon="x-alt"]') ? wa.sendButton() : null;
  };
  // Named by aria-label in the languages we can name, then found by structure.
  wa.searchBox = function () {
    return one('input[aria-label*="Search" i]')
      || one('input[aria-label*="Buscar" i]')
      || one('input[data-tab="3"]')
      || one('div[contenteditable="true"][data-tab="3"]')
      || one('#side [contenteditable="true"]')
      || one('#side [role="textbox"]')
      || one('#side input');
  };
  // The header's span[title] is not the name: that is the subtitle (group
  // members, last seen). Emoji are drawn as images, so their alt text has to be
  // put back for the name to equal the one in the chat list.
  wa.CHAT_TITLE = '[data-testid="conversation-info-header-chat-title"]';
  wa.chatName = function () {
    var h = one('#main header');
    var el = h && (one(wa.CHAT_TITLE, h) || one('span[dir]', h) || one('span[title]', h));
    if (!el) return '';
    var read = function (n) {
      if (n.nodeType === 3) return n.nodeValue;
      if (n.nodeName === 'IMG') return n.getAttribute('alt') || '';
      return [].map.call(n.childNodes, read).join('');
    };
    return read(el).replace(/\s+/g, ' ').trim();
  };
  // Types into the message box. insertText drops the line breaks there, so text
  // with several lines goes in as a paste, which WhatsApp's editor handles.
  wa.type = function (box, text) {
    box.focus();
    if (text.indexOf('\n') < 0)
      return document.execCommand('insertText', false, text);
    var data = new DataTransfer();
    data.setData('text/plain', text);
    var paste = new ClipboardEvent('paste',
      { clipboardData: data, bubbles: true, cancelable: true });
    box.dispatchEvent(paste);
    if (paste.defaultPrevented) return true; // the editor took it
    text.split('\n').forEach(function (line, i) {
      if (i) document.execCommand('insertLineBreak', false, null);
      if (line) document.execCommand('insertText', false, line);
    });
    return true;
  };
  wa.press = function (btn) {
    var r = btn.getBoundingClientRect();
    var cx = r.left + r.width / 2, cy = r.top + r.height / 2;
    ['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'click'].forEach(function (type) {
      var Ev = type.indexOf('pointer') === 0 ? PointerEvent : MouseEvent;
      try {
        btn.dispatchEvent(new Ev(type, { bubbles: true, cancelable: true,
          clientX: cx, clientY: cy, button: 0 }));
      } catch (e) {}
    });
  };
  return wa;
})())JS";

// Each part is only expected when something else on the page says it should be
// there: an empty account has no rows, and a channel has no message box.
const char *const kCheck = R"JS((function () {
  try {
    var wa = __WA__, missing = [];
    var need = function (name, there) { if (!there) missing.push(name); };
    var pane = document.querySelector('#pane-side');
    if (pane) {
      need('search box', wa.searchBox());
      var rows = pane.querySelectorAll('[role="row"]');
      if (pane.querySelector('span[title]')) need('chat rows', rows.length);
      if (rows.length) need('chat names', pane.querySelector('[role="row"] span[title]'));
    }
    var main = document.querySelector('#main');
    if (main && main.querySelector('footer')) {
      need('chat header', main.querySelector('header'));
      if (main.querySelector('header')) need('chat title', main.querySelector('header ' + wa.CHAT_TITLE));
      if (main.querySelector('footer [contenteditable], footer [role="textbox"]')) {
        var box = wa.composer();
        need('message box', box);
        if (box && (box.textContent || '').trim()) need('send button', wa.sendButton());
      }
      var pre = main.querySelector('[data-pre-plain-text]');
      var text = main.querySelector('.selectable-text');
      if (pre) need('message rows', main.querySelector('[role="row"] [data-pre-plain-text]'));
      if (pre) need('message text', text);
    }
    return JSON.stringify({
      list: !!pane,
      // The QR page and the loading screen have no chat list either.
      busy: !!document.querySelector('canvas,progress,[role="progressbar"]'),
      missing: missing
    });
  } catch (e) { return ''; }
})())JS";

} // namespace

namespace WaSelectors {

QString withPage(const QString &script) {
  QString out = script;
  return out.replace(QLatin1String("__WA__"), QLatin1String(kPageObject));
}

QString checkScript() { return withPage(QString::fromLatin1(kCheck)); }

QStringList PageCheck::update(const QJsonObject &result) {
  if (!result.contains(QStringLiteral("list")))
    return {}; // the page was not ready to answer
  m_checked = true;
  m_sawList |= result.value(QStringLiteral("list")).toBool();

  QStringList missing;
  for (const QJsonValue &v : result.value(QStringLiteral("missing")).toArray())
    missing << v.toString();
  // Other sections (status, calls) hide the list, so it is only suspicious if it
  // has never been seen.
  if (!m_sawList && !result.value(QStringLiteral("busy")).toBool())
    missing << QStringLiteral("chat list");

  for (auto it = m_streak.begin(); it != m_streak.end();) {
    if (missing.contains(it.key()))
      ++it;
    else
      it = m_streak.erase(it);
  }
  QStringList fresh;
  for (const QString &name : std::as_const(missing)) {
    if (++m_streak[name] < kConfirmAfter || m_confirmed.contains(name))
      continue;
    m_confirmed.insert(name);
    fresh << name;
  }
  return fresh;
}

QString PageCheck::summary() const {
  if (!m_checked)
    return QStringLiteral("not checked yet");
  if (m_confirmed.isEmpty())
    return QStringLiteral("nothing missing");
  QStringList names(m_confirmed.cbegin(), m_confirmed.cend());
  names.sort();
  return QStringLiteral("not found: ") + names.join(QStringLiteral(", "));
}

void setLastSummary(const QString &summary) { g_summary = summary; }
QString lastSummary() {
  return g_summary.isEmpty() ? QStringLiteral("not checked yet") : g_summary;
}

} // namespace WaSelectors
