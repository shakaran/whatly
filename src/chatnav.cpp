#include "chatnav.h"
#include "waselectors.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>

namespace {
// A JSON string literal for embedding a value safely in the script: serialise a
// one-element array and strip the brackets, leaving a properly-escaped "…".
QString jsonString(const QString &s) {
  const QByteArray a =
      QJsonDocument(QJsonArray{QJsonValue(s)}).toJson(QJsonDocument::Compact);
  const QString r = QString::fromUtf8(a).trimmed(); // ["…"]
  return r.mid(1, r.length() - 2);
}
} // namespace

namespace ChatNav {

QString unreadChatsScript(int limit) {
  if (limit < 1)
    limit = 1;
  return QStringLiteral(R"JS(
(function(){
  var pane = document.querySelector('#pane-side');
  if (!pane) return '[]';
  var rows = pane.querySelectorAll('[role="row"]');
  var out = [];
  for (var i = 0; i < rows.length; i++) {
    var row = rows[i];
    var nameEl = row.querySelector('span[title]');
    if (!nameEl) continue;
    // The unread badge is a leaf span whose whole text is the count; timestamps
    // contain ":" so they are excluded. Locale-independent.
    var count = 0;
    var spans = row.querySelectorAll('span');
    for (var j = 0; j < spans.length; j++) {
      var t = (spans[j].textContent || '').trim();
      if (spans[j].children.length === 0 && /^\d{1,4}$/.test(t)) count = parseInt(t, 10);
    }
    if (count > 0) {
      out.push({ name: nameEl.getAttribute('title'), count: count });
      if (out.length >= %1) break;
    }
  }
  return JSON.stringify(out);
})()
)JS").arg(limit);
}

QString listedChatsScript(int limit) {
  if (limit < 1)
    limit = 1;
  return QStringLiteral(R"JS(
(function(){
  var pane = document.querySelector('#pane-side');
  if (!pane) return '[]';
  var rows = pane.querySelectorAll('[role="row"]');
  var out = [];
  for (var i = 0; i < rows.length; i++) {
    var row = rows[i];
    var nameEl = row.querySelector('span[title]');
    if (!nameEl) continue;
    var title = nameEl.getAttribute('title');
    if (!title) continue;
    var count = 0;
    var spans = row.querySelectorAll('span');
    for (var j = 0; j < spans.length; j++) {
      var t = (spans[j].textContent || '').trim();
      if (spans[j].children.length === 0 && /^\d{1,4}$/.test(t)) count = parseInt(t, 10);
    }
    out.push({ name: title, count: count });
    if (out.length >= %1) break;
  }
  return JSON.stringify(out);
})()
)JS").arg(limit);
}

QString unreadDigestScript(int limit) {
  if (limit < 1)
    limit = 1;
  return QStringLiteral(R"JS(
(function(){
  var pane = document.querySelector('#pane-side');
  if (!pane) return '[]';
  var rows = pane.querySelectorAll('[role="row"]');
  var out = [];
  for (var i = 0; i < rows.length; i++) {
    var row = rows[i];
    var titled = row.querySelectorAll('span[title]');
    if (!titled.length) continue;
    var name = titled[0].getAttribute('title');
    // Same badge detection as unreadChatsScript: a leaf span that is all digits.
    var count = 0;
    var spans = row.querySelectorAll('span');
    for (var j = 0; j < spans.length; j++) {
      var t = (spans[j].textContent || '').trim();
      if (spans[j].children.length === 0 && /^\d{1,4}$/.test(t)) count = parseInt(t, 10);
    }
    if (count <= 0) continue;
    // Prefer a second titled span (WhatsApp gives the preview one a title too);
    // otherwise take the row's own text with the name removed, so no obfuscated
    // class is relied on.
    var preview = '';
    for (var k = 1; k < titled.length; k++) {
      var p = (titled[k].getAttribute('title') || '').trim();
      if (p && p !== name) { preview = p; break; }
    }
    if (!preview) {
      var full = (row.innerText || '').replace(/\s+/g, ' ').trim();
      preview = full.split(name).join(' ').trim();
    }
    out.push({ name: name, count: count, preview: preview.slice(0, 300) });
    if (out.length >= %1) break;
  }
  return JSON.stringify(out);
})()
)JS").arg(limit);
}

QString currentChatNameScript() {
  return WaSelectors::withPage(QStringLiteral("__WA__.chatName()"));
}

QString readMessagesScript(int limit) {
  return WaSelectors::withPage(QStringLiteral(R"JS(
(function(){
  var main = document.querySelector('#main');
  var chat = __WA__.chatName();
  var out = [];
  var rows = chat ? main.querySelectorAll('[role="row"]') : [];
  for (var i = 0; i < rows.length; i++) {
    var body = rows[i].querySelector('.selectable-text');
    var text = body ? (body.innerText || '') : '';
    if (!text) continue;
    // "[18:04, 23/12/2026] Name: "
    var pre = rows[i].querySelector('[data-pre-plain-text]');
    var m = pre && /^\s*\[(.*?)\]\s*(.*?):\s*$/.exec(
      pre.getAttribute('data-pre-plain-text') || '');
    out.push({ from: m ? m[2] : '', time: m ? m[1] : '', text: text });
  }
  return JSON.stringify({ chat: chat, messages: out.slice(-%1) });
})()
)JS").arg(qMax(1, limit)));
}

QString startHistoryScript(const QString &name, int limit, qint64 before) {
  return QStringLiteral(R"JS(
(function(){
  var NAME = %1, LIMIT = %2, BEFORE = %3, BUDGET = 8000;
  var job = window.__whatlyHistory = { result: '' };
  function sleep(ms) { return new Promise(function (r) { setTimeout(r, ms); }); }
  function two(n) { return (n < 10 ? '0' : '') + n; }
  function time(t) {
    var d = new Date(t * 1000);
    return d.getFullYear() + '-' + two(d.getMonth() + 1) + '-' + two(d.getDate()) +
           ' ' + two(d.getHours()) + ':' + two(d.getMinutes());
  }
  function sender(m, chat) {
    if (m.id.fromMe) return 'me';
    if (chat.id.server !== 'g.us') return chat.formattedTitle || '';
    var s = m.senderObj || {}, name = '';
    try { name = window.require('WAWebFrontendContactGetters').getFormattedName(s); }
    catch (e) {}
    return name || s.name || s.pushname || m.notifyName || '';
  }
  function text(m) {
    // The body of anything with a file is a thumbnail, not text.
    return String((m.type === 'chat' ? m.body : m.type === 'poll_creation' ? m.pollName
      : m.type === 'vcard' ? m.vcardFormattedName : m.caption) || '');
  }
  (async function () {
    var chats = window.require('WAWebChatCollection').ChatCollection.getModelsArray()
      .filter(function (c) { return c.formattedTitle === NAME && !c.isLocked; });
    if (chats.length !== 1)
      throw new Error(chats.length ? 'More than one chat has that name.'
                                   : 'No chat has exactly that name.');
    var chat = chats[0], end = Date.now() + BUDGET;
    var load = window.require('WAWebChatLoadMessages').loadEarlierMsgs;
    var loaded = function () {
      return chat.msgs.getModelsArray().slice()
        .sort(function (a, b) { return a.t - b.t; });
    };
    var found = function () {
      return loaded().filter(function (m) { return m.t < BEFORE && text(m); });
    };
    // One more than asked for: that is how it knows whether there are more.
    var none = 0, late = false;
    while (none < 3 && found().length <= LIMIT) {
      var state = chat.msgs.msgLoadState;
      if (state && state.noEarlierMsgs) { none = 3; break; }
      if (Date.now() > end) { late = true; break; }
      var got = await Promise.race([load({ chat: chat }),
        sleep(Math.max(1, end - Date.now())).then(function () { return 'late'; })]);
      if (got === 'late') { late = true; break; }
      if (got && got.length) none = 0;
      else { none++; await sleep(200); }
    }
    var all = found();
    // Nothing yet, but there may be: an empty answer would say that there is not.
    if (late && !all.length) {
      var first = loaded()[0];
      throw new Error('Still loading older messages' +
        (first ? ', back to ' + time(first.t) + ' so far' : '') + '. Ask again.');
    }
    var from = Math.max(0, all.length - LIMIT);
    while (from > 0 && all[from - 1].t === all[from].t) from--;
    job.result = JSON.stringify({ chat: NAME, more: from > 0 || none < 3,
      messages: all.slice(from).map(function (m) {
        return { from: sender(m, chat), time: time(m.t), text: text(m), t: m.t };
      }) });
  })().catch(function (e) {
    job.result = JSON.stringify({ error: String((e && e.message) || e) });
  });
})();
)JS").arg(jsonString(name)).arg(qMax(1, limit)).arg(before);
}

QString historyResultScript() {
  return QStringLiteral(
      "(window.__whatlyHistory ? window.__whatlyHistory.result : '')");
}

QString markReadScript(const QString &name, const QString &id) {
  return QStringLiteral(R"JS(
(function(){
  var NAME = %1, ID = %2;
  try {
    var all = window.require('WAWebChatCollection').ChatCollection.getModelsArray();
    var found = all.filter(function (c) {
      return ID.indexOf('@') > 0 && c.id && String(c.id._serialized || c.id) === ID;
    });
    if (!found.length)
      found = all.filter(function (c) { return c.formattedTitle === NAME; });
    if (found.length !== 1) return 'not-found';
    // Its own "mark as read" waits until the window has focus, which is just what
    // a notification button is there to avoid.
    found[0].markedUnread = false;
    var sent = window.require('WAWebUpdateUnreadChatAction')
      .sendSeen({ chat: found[0], afterAvailable: false });
    if (sent && sent.catch) sent.catch(function () {});
    return 'ok';
  } catch (e) { return 'failed'; }
})();
)JS").arg(jsonString(name), jsonString(id));
}

QString openChatByNameScript(const QString &name, const QString &id) {
  return QStringLiteral(R"JS(
(function(){
  var NAME = %1, ID = %2;
  if (ID) {
    try {
      var exact = window.require('WAWebChatCollection').ChatCollection
        .getModelsArray().filter(function (c) { return c.id._serialized === ID; });
      if (exact.length === 1) {
        window.require('WAWebCmd').Cmd.openChatBottom({ chat: exact[0] });
        return 'ok';
      }
    } catch (e) {}
  }
  var tries = 0;
  var attempt = function () {
    var pane = document.querySelector('#pane-side');
    var rows = pane ? pane.querySelectorAll('[role="row"]') : [];
    var el = null;
    for (var i = 0; i < rows.length; i++) {
      var n = rows[i].querySelector('span[title]');
      if (n && n.getAttribute('title') === NAME) { el = n; break; }
    }
    if (!el && pane) {
      // The list only draws the rows on screen, so an older chat has none. Then
      // WhatsApp's own way of opening it, if the name is one chat's and no more.
      try {
        var all = window.require('WAWebChatCollection').ChatCollection
          .getModelsArray().filter(function (c) { return c.formattedTitle === NAME; });
        if (all.length === 1) {
          window.require('WAWebCmd').Cmd.openChatBottom({ chat: all[0] });
          return 'ok';
        }
      } catch (e) {}
    }
    if (!el) {
      // Keep asking for a few seconds rather than deciding on the first look.
      // This also runs against a page that has only just been built — for an
      // account that had none until its chat was picked out of the tray — and
      // such a page has no chat list yet, then fills it in progressively.
      if (++tries < 20) { setTimeout(attempt, 250); return 'waiting'; }
      return pane ? 'not-found' : 'no-pane';
    }
    var r = el.getBoundingClientRect();
    var cx = r.x + r.width / 2, cy = r.y + r.height / 2;
    var opts = { bubbles: true, cancelable: true, view: window,
                 clientX: cx, clientY: cy, button: 0,
                 pointerId: 1, pointerType: 'mouse', isPrimary: true };
    el.dispatchEvent(new PointerEvent('pointerdown', opts));
    el.dispatchEvent(new MouseEvent('mousedown', opts));
    el.dispatchEvent(new PointerEvent('pointerup', opts));
    el.dispatchEvent(new MouseEvent('mouseup', opts));
    el.dispatchEvent(new MouseEvent('click', opts));
    return 'ok';
  };
  return attempt();
})()
)JS").arg(jsonString(name), jsonString(id));
}

QString focusSearchScript() {
  return WaSelectors::withPage(QStringLiteral(R"JS(
(function(){
  // Ctrl+F means "find in what I am looking at". With a conversation open, that
  // is the conversation — WhatsApp's own search-within-chat, the magnifier in the
  // chat header — and not the chat list's search box, which is a different
  // question entirely. The list search is what it falls back to when there is no
  // conversation open to search.
  var tries = 0;
  function vis(e) {
    var r = e.getBoundingClientRect();
    return r.width > 0 && r.height > 0;
  }
  function focusIn(el) {
    el.focus();
    // Select what is already there, so typing replaces the old term rather than
    // appending to it. Not every element type has select().
    if (typeof el.select === 'function') { try { el.select(); } catch (e) {} }
    else {
      try {
        var r = document.createRange();
        r.selectNodeContents(el);
        var s = window.getSelection();
        s.removeAllRanges();
        s.addRange(r);
      } catch (e) {}
    }
  }
  // The magnifier in the open conversation's header. data-icon is WhatsApp's own
  // attribute and survives their builds; every class around it is obfuscated and
  // does not. The aria-label pass is for builds that drop the attribute, and it
  // can only cover the languages it names, which is why it is second.
  function headerSearch() {
    var main = document.querySelector('#main');
    var header = main && main.querySelector('header');
    if (!header) return null;
    var icon = header.querySelector('[data-icon^="search"]');
    if (icon) return icon.closest('button') || icon;
    var btns = header.querySelectorAll('button');
    for (var i = 0; i < btns.length; i++) {
      var l = (btns[i].getAttribute('aria-label') || '').toLowerCase();
      if (/search|buscar|recherch|such|cerca|procur|ricerc|zoek|поиск|szukaj|serĉ/.test(l))
        return btns[i];
    }
    return null;
  }
  // The field the search panel opens with: it is in neither the chat list
  // (#side) nor the conversation (#main), because WhatsApp puts the panel in its
  // own pane beside them. That places it without naming a single class, and it
  // is also what keeps this off the message composer, which lives inside #main.
  function panelBox() {
    var all = document.querySelectorAll(
      'input,[contenteditable="true"],[role="textbox"]');
    for (var i = 0; i < all.length; i++) {
      var e = all[i];
      if (e.closest('#side') || e.closest('#main')) continue;
      if (vis(e)) return e;
    }
    return null;
  }
  // A plain click is ignored by parts of this UI, so send the sequence it does
  // react to, the same one the chat-opening script uses.
  function press(el) {
    var r = el.getBoundingClientRect();
    var o = { bubbles: true, cancelable: true, view: window,
              clientX: r.x + r.width / 2, clientY: r.y + r.height / 2,
              button: 0, pointerId: 1, pointerType: 'mouse', isPrimary: true };
    el.dispatchEvent(new PointerEvent('pointerdown', o));
    el.dispatchEvent(new MouseEvent('mousedown', o));
    el.dispatchEvent(new PointerEvent('pointerup', o));
    el.dispatchEvent(new MouseEvent('mouseup', o));
    el.dispatchEvent(new MouseEvent('click', o));
  }
  function waitForPanel() {
    var b = panelBox();
    if (b) { focusIn(b); return 'chat-search'; }
    if (++tries < 15) { setTimeout(waitForPanel, 100); return 'waiting'; }
    return 'chat-search-no-field';
  }

  var btn = headerSearch();
  if (btn) { press(btn); return waitForPanel(); }

  // No conversation open. The chat list's own search box is the sensible answer,
  // named by aria-label in the languages we can name and found structurally
  // otherwise — the one input inside #side — so the key is not dead elsewhere.
  var listBox = __WA__.searchBox;
  function attemptList() {
    var b = listBox();
    if (b && vis(b)) { focusIn(b); return 'list-search'; }
    if (++tries < 15) { setTimeout(attemptList, 150); return 'waiting'; }
    return 'not-found';
  }
  // Collapsed, that box is clipped to a sliver, so focusing it is no use: open
  // the list first, which is what a click up there does. Same test the sidebar
  // buttons use for the collapsed state. Expanding is a round trip through the
  // app, hence the retry.
  var strip = document.getElementById('whatly-chatlist-strip');
  if (strip && strip.textContent && window.__whatlyBridge &&
      window.__whatlyBridge.toggleChatListStrip)
    window.__whatlyBridge.toggleChatListStrip();
  return attemptList();
})()
)JS"));
}

QString unreadSummaryScript(bool includeMuted, bool includeArchived) {
  return QStringLiteral(R"JS(
(function(){
  var INCLUDE_MUTED = %1, INCLUDE_ARCHIVED = %2;
  // Counting the drawn rows, for when the database cannot be read. Same badge
  // detection as unreadChatsScript: a leaf span whose whole text is a number.
  function fromList(){
    var pane = document.querySelector('#pane-side');
    if (!pane) return null;
    var rows = pane.querySelectorAll('[role="row"]');
    var chats = 0, messages = 0;
    for (var i = 0; i < rows.length; i++) {
      var spans = rows[i].querySelectorAll('span'), n = 0;
      for (var j = 0; j < spans.length; j++) {
        var t = (spans[j].textContent || '').trim();
        if (spans[j].children.length === 0 && /^\d{1,4}$/.test(t)) n = parseInt(t, 10);
      }
      if (n > 0) { chats++; messages += n; }
    }
    // No muted split from here: a drawn row does not say whether its chat is
    // muted, and reporting nought muted would be a lie rather than an absence.
    return { chats: chats, messages: messages, source: 'list' };
  }

  // runJavaScript does not await a promise — it would hand back the promise
  // object itself — and reading a database cannot be anything but asynchronous.
  // So the answer is kept on the page: every call returns what was last worked
  // out and starts the next read, and with a call every few seconds the number
  // is at most one beat behind. Until the first read lands, the drawn rows
  // answer, which is right for the top of the list and wrong only for what has
  // scrolled out of it.
  async function fromDatabase(){
    if (!indexedDB.databases) return null;
    var dbs = await indexedDB.databases();
    var name = null;
    for (var i = 0; i < dbs.length; i++)
      if (dbs[i].name === 'model-storage') name = dbs[i].name;
    if (!name) return null;

    var db = await new Promise(function(resolve, reject){
      var r = indexedDB.open(name);
      r.onsuccess = function(){ resolve(r.result); };
      r.onerror = function(){ reject(r.error); };
      r.onblocked = function(){ reject(new Error('blocked')); };
    });
    if (!db.objectStoreNames.contains('chat')) { db.close(); return null; }

    // A cursor rather than getAll(): this runs every few seconds, and getAll on
    // a chat store of several hundred records deserialises every field of every
    // one of them to read two.
    // `walked` is the difference between "nothing is unread" and "the read did
    // not finish". Resolving the error paths with the counters as they stand
    // would report a confident zero and clear every badge.
    // chats/messages are the badge's figure — what the settings say to count.
    // mutedChats/mutedMessages are the same set's muted part, counted whatever the
    // muted setting says, because the tooltip shows the split and the badge cannot.
    var chats = 0, messages = 0, mutedChats = 0, mutedMessages = 0, walked = false;
    await new Promise(function(resolve){
      var tx = db.transaction('chat', 'readonly');
      var req = tx.objectStore('chat').openCursor();
      req.onsuccess = function(){
        var cur = req.result;
        if (!cur) { walked = true; resolve(); return; }
        var c = cur.value || {};
        // Skip non-conversation records in model-storage (Channels, Status
        // broadcasts, and Community parent containers) that never appear in
        // the Chats list or its Unread filter (#135).
        var cid = String(c.id || '');
        if (cid === 'status@broadcast' || /@newsletter$/.test(cid) ||
            c.isParentGroup || c.isNewsletter || c.isBroadcast) {
          cur.continue();
          return;
        }
        // Archived is the pile deliberately put away, and muted is the chat
        // that was told not to interrupt — both still carry a pill in their
        // list, so whether they belong in the total is a matter of how someone
        // uses WhatsApp rather than of fact, and both are settings.
        var isMuted = !!(c.muteExpiration || c.isAutoMuted);
        if (!INCLUDE_ARCHIVED && c.archive) {
          cur.continue();
          return;
        }
        var n = c.unreadCount | 0;
        // A chat marked unread by hand has no messages to count, and WhatsApp
        // records it as a negative count or as a flag depending on the build.
        // It belongs in the total either way: it carries a pill in the list and
        // it appears under the list's own "unread" filter, which is the set this
        // number is meant to be the size of.
        var marked = n < 0 || !!c.markedUnread;
        if (n > 0 || marked) {
          var msgs = (n > 0 ? n : 0);
          if (isMuted) { mutedChats++; mutedMessages += msgs; }
          // The muted filter is applied here rather than above, so a muted chat
          // still reaches the split even when it is kept off the badge.
          if (INCLUDE_MUTED || !isMuted) { chats++; messages += msgs; }
        }
        cur.continue();
      };
      req.onerror = function(){ resolve(); };
      tx.onabort = function(){ resolve(); };
    });
    db.close();
    return walked ? { chats: chats, messages: messages, mutedChats: mutedChats,
                      mutedMessages: mutedMessages, source: 'db' }
                  : null;
  }

  // The cache is per set of filters: change a setting and the number worked out
  // under the old one is not an answer to the new question, so it is dropped
  // rather than shown for one more beat.
  var key = (INCLUDE_MUTED ? 'm' : '-') + (INCLUDE_ARCHIVED ? 'a' : '-');
  var W = window.__whatlyUnread ||
          (window.__whatlyUnread = { known: null, busy: false, at: 0, key: key });
  if (W.key !== key) { W.known = null; W.at = 0; W.key = key; }
  // Asked often — a title change is not the only way an unread count moves — so
  // the read itself is throttled here rather than at the call site. A changed
  // setting resets the clock above, because that answer is wanted at once.
  if (!W.busy && Date.now() - (W.at || 0) > 2500) {
    W.busy = true;
    W.at = Date.now();
    fromDatabase()
      .then(function(r){ if (r) W.known = r; })
      .catch(function(){})
      .then(function(){ W.busy = false; });
  }
  return JSON.stringify(W.known || fromList() ||
                        { chats: 0, messages: 0, source: 'none' });
})()
)JS")
      .arg(includeMuted ? QStringLiteral("true") : QStringLiteral("false"),
           includeArchived ? QStringLiteral("true") : QStringLiteral("false"));
}

} // namespace ChatNav
