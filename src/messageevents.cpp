#include "messageevents.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace {
QString jsonString(const QString &s) {
  const QString array =
      QString::fromUtf8(QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact));
  return array.mid(1, array.size() - 2);
}
} // namespace

QString MessageEvents::startScript(const QString &accountName) {
  return QStringLiteral(R"JS(
(function () {
  if (window.__whatlyEvents) {
    window.__whatlyEvents.on = true;
    window.__whatlyEvents.account = %1;
    return 'ok';
  }
  var state = window.__whatlyEvents = { on: true, account: %1 };
  var SKIP = ['e2e_notification', 'notification_template', 'notification', 'gp2',
              'protocol', 'broadcast_notification', 'ciphertext', 'debug',
              'revoked', 'call_log', 'reaction'];
  var since = Math.floor(Date.now() / 1000), seen = new Set(), tries = 0;
  function str(id) {
    return id ? id._serialized || id.toString() : '';
  }
  function sender(m, chat) {
    var id = m.author || m.id.participant || m.from, c = null;
    try { c = window.require('WAWebContactCollection').ContactCollection.get(id); }
    catch (e) {}
    return (c && (c.name || c.pushname)) || m.notifyName ||
           (chat.id.server === 'g.us' ? str(id).split('@')[0] : chat.formattedTitle);
  }
  function added(m) {
    try {
      // Older messages are added too, whenever a chat is scrolled back.
      if (!state.on || !m || !m.id || m.id.fromMe || !(m.t >= since) ||
          SKIP.indexOf(m.type) >= 0 || seen.has(m.id.id)) return;
      var chat = window.require('WAWebChatCollection').ChatCollection.get(m.id.remote);
      if (!chat || chat.isLocked ||
          ['c.us', 'lid', 'g.us'].indexOf(chat.id.server) < 0) return;
      seen.add(m.id.id);
      if (seen.size > 2000) seen.delete(seen.values().next().value);
      // The body of a picture is its thumbnail, not text.
      var text = m.type === 'chat' ? m.body : m.caption;
      window.__whatlyBridge.messageArrived(JSON.stringify({
        account: state.account, chat: chat.formattedTitle || '', chatId: str(chat.id),
        group: chat.id.server === 'g.us', from: sender(m, chat), id: m.id.id,
        time: new Date(m.t * 1000).toISOString(), type: m.type, text: text || '' }));
    } catch (e) {}
  }
  function attach() {
    try {
      window.require('WAWebMsgCollection').MsgCollection.on('add', added);
      return 'ok';
    } catch (e) {
      if (++tries < 60) { setTimeout(attach, 2000); return 'waiting'; }
      window.__whatlyEvents = null;
      return 'failed';
    }
  }
  return attach();
})();
)JS").arg(jsonString(accountName));
}

QString MessageEvents::stopScript() {
  return QStringLiteral("if(window.__whatlyEvents)window.__whatlyEvents.on=false;");
}
