// Sending: from the command line, the local API, an AI client and links, and the automatic replies.
#include "mainwindow.h"

#include "appimagesignature.h"
#include "autoreply.h"
#include "cloudapi.h"
#include "common.h"
#include "messageevents.h"
#include "localapi.h"
#include "messageproposal.h"
#include "messaging.h"
#include "quickcompose.h"
#include "scheduledmessages.h"
#include "waselectors.h"

#include <QApplication>
#include <QDateTime>
#include <QDebug>
#include <QDialog>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeDatabase>
#include <QPointer>
#include <QTimer>
#include <QWebEnginePage>

#include <utility>

void MainWindow::commandSend(const Messaging::SendCommand &cmd) {
  using namespace Messaging;

  // App Lock gate (issue #41): while the app is locked, refuse to send. This is
  // the single choke point for the interactive Quick Compose box, the CLI
  // `--send` and the local HTTP API. Scheduled messages have their own delivery
  // path (not this one), so they still fire while locked, as intended.
  if (m_lockWidget && m_lockWidget->getIsLocked()) {
    showNotification(QApplication::applicationDisplayName(),
                     tr("Whatly is locked. Unlock it to send messages."));
    return;
  }

  if (cmd.backend == Backend::Cloud) {
    // The Cloud API needs no page. The CLI sends cloud headlessly before this
    // IPC handler is reached, but the local HTTP API routes cloud sends here, so
    // perform them directly.
    const Recipient rc = parseRecipient(cmd.to);
    if (rc.kind != RecipientKind::PhoneNumber) {
      showNotification(QApplication::applicationDisplayName(),
                       tr("The Cloud API needs a phone number as the recipient."));
      return;
    }
    if (!CloudApi::isConfigured()) {
      showNotification(QApplication::applicationDisplayName(),
                       tr("The Cloud API is not configured."));
      return;
    }
    const CloudApi::Result res =
        cmd.file.isEmpty() ? CloudApi::sendText(rc.value, cmd.message)
                           : CloudApi::sendMediaFile(rc.value, cmd.file,
                                                     cmd.message);
    if (!res.ok)
      showNotification(QApplication::applicationDisplayName(),
                       tr("Cloud API send failed: %1").arg(res.error));
    return;
  }

  const Recipient r = parseRecipient(cmd.to);
  if (r.kind == RecipientKind::PhoneNumber) {
    if (!cmd.file.isEmpty()) {
      sendAttachmentViaWeb(r.value, cmd.file, cmd.message);
      return;
    }
    // Reuse the scheduled-message automation: an entry due now is sent
    // immediately (add() calls checkDue()), through WhatsApp Web, with the same
    // one-in-flight queue and result reporting.
    if (m_scheduledMessages)
      m_scheduledMessages->add(r.value, QString(), cmd.message,
                               QDateTime::currentDateTime());
    return;
  }

  if (r.kind == RecipientKind::ContactName || r.kind == RecipientKind::GroupId) {
    sendByNameViaWeb(r, cmd.message, cmd.file);
    return;
  }

  showNotification(QApplication::applicationDisplayName(),
                   tr("Could not understand the recipient: %1").arg(cmd.to));
}

void MainWindow::proposeMessage(const LocalApi::ProposeCommand &cmd,
                                const LocalApi::ReadReply &reply) {
  const auto refuse = [&reply](int status, const QString &why) {
    reply(status, LocalApi::jsonField(QStringLiteral("error"), why));
  };
  if (m_lockWidget && m_lockWidget->getIsLocked())
    return refuse(423, QStringLiteral("Whatly is locked."));
  if (m_proposalReply)
    return refuse(409, QStringLiteral("Another message is waiting for the user."));
  QPointer<QWebEnginePage> page = m_webEngine ? m_webEngine->page() : nullptr;
  if (!page)
    return refuse(503, QStringLiteral("No WhatsApp window is open."));
  m_proposalReply = reply;

  auto *dialog = new MessageProposalDialog(accountTitle(m_activeAccount),
                                           cmd.chat, cmd.text, this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  connect(dialog, &QDialog::finished, this, [this, dialog, page, cmd](int r) {
    const QString key = QStringLiteral("error");
    if (r != QDialog::Accepted)
      return dialog->timedOut()
                 ? finishProposal(408, key,
                                  QStringLiteral("The user did not answer. "
                                                 "Nothing was sent."))
                 : finishProposal(403, key,
                                  QStringLiteral("The user refused. Nothing was "
                                                 "sent."));
    // Accepted for the account it was shown with, on an unlocked app.
    if ((m_lockWidget && m_lockWidget->getIsLocked()) || !page || !m_webEngine ||
        m_webEngine->page() != page)
      return finishProposal(409, key,
                            QStringLiteral("Whatly was locked or changed account "
                                           "meanwhile. Nothing was sent."));
    static int counter = 0;
    m_proposalId = QStringLiteral("proposal-%1").arg(++counter);
    // A little over the page's own 45 s, so its answer arrives first.
    QTimer::singleShot(50000, this, [this, id = m_proposalId] {
      if (m_proposalId == id)
        finishProposal(504, QStringLiteral("error"),
                       QStringLiteral("Accepted, but Whatly could not confirm "
                                      "that it was sent. Ask the user to check "
                                      "the chat; do not send it again."));
    });
    sendByNameViaWeb({Messaging::RecipientKind::ContactName, cmd.chat}, cmd.text,
                     QString(), m_proposalId);
  });
  dialog->show();
  QApplication::alert(dialog);
}

void MainWindow::finishProposal(int status, const QString &key,
                                const QString &text) {
  const bool accepted = !m_proposalId.isEmpty();
  m_proposalId.clear();
  // Cleared first: a reply may bring the next request in.
  const LocalApi::ReadReply reply = std::exchange(m_proposalReply, nullptr);
  if (accepted && status != 200)
    showNotification(QApplication::applicationDisplayName(),
                     tr("The message you accepted could not be sent. Check the "
                        "chat."));
  if (reply)
    reply(status, LocalApi::jsonField(key, text));
}

void MainWindow::sendByNameViaWeb(const Messaging::Recipient &recipient,
                                  const QString &text, const QString &filePath,
                                  const QString &proposalId) {
  using namespace Messaging;
  if (!m_webEngine || !m_webEngine->page()) {
    showNotification(QApplication::applicationDisplayName(),
                     tr("No WhatsApp window is open"));
    return;
  }
  // Leave a job the injected name-sender script (see nameSenderScriptSource)
  // picks up: it opens the chat by exact-title search (or, for a group id, via
  // the internal store) and then sends. No navigation, so the currently open
  // session and login are reused.
  QJsonObject job;
  job["kind"] = recipient.kind == RecipientKind::GroupId
                    ? QStringLiteral("groupid")
                    : QStringLiteral("name");
  job["query"] = recipient.value;
  job["text"] = text; // the message, or the caption when a file is attached
  if (!proposalId.isEmpty()) {
    job["id"] = proposalId;
    job["exact"] = true; // never merged with a draft already in the box
  }

  // Optional attachment: read it here and ride it into the page as base64 (the
  // same size cap and transport as sendAttachmentViaWeb). When present, `text`
  // becomes the media caption.
  if (!filePath.isEmpty()) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
      showNotification(QApplication::applicationDisplayName(),
                       tr("Could not read the file to send: %1").arg(filePath));
      return;
    }
    const QByteArray bytes = f.readAll();
    f.close();
    constexpr qint64 kMaxWebAttachmentBytes = 3 * 1024 * 1024;
    if (bytes.size() > kMaxWebAttachmentBytes) {
      showNotification(
          QApplication::applicationDisplayName(),
          tr("The file is too large to send over the web backend."));
      return;
    }
    QJsonObject attach;
    attach["name"] = QFileInfo(filePath).fileName();
    attach["mime"] = QMimeDatabase().mimeTypeForFile(filePath).name();
    attach["b64"] = QString::fromLatin1(bytes.toBase64());
    job["attach"] = attach;
  }

  const QString jobJson =
      QString::fromUtf8(QJsonDocument(job).toJson(QJsonDocument::Compact));

  const QString js =
      QStringLiteral("(function(){try{var job=%1;"
                     "job.deadline=Date.now()+45000;"
                     "sessionStorage.setItem('whatlyNameJob',"
                     "JSON.stringify(job));}"
                     "catch(e){console.error('whatly name: '+e);}})();")
          .arg(jobJson);
  m_webEngine->page()->runJavaScript(js);

  showNotification(
      QApplication::applicationDisplayName(),
      recipient.kind == RecipientKind::GroupId
          ? tr("Opening the group and sending…")
          : tr("Opening the chat with \"%1\" and sending…").arg(recipient.value));
}

void MainWindow::handleCloudIncoming(const QString &from, const QString &text) {
  // A Cloud API webhook delivered an incoming message. Evaluate the same
  // auto-reply rules used for the web session; if one matches, reply straight
  // back through the Cloud API (no page needed).
  const QString reply = AutoReply::replyFor(text);
  if (reply.isEmpty())
    return;
  const CloudApi::Result res = CloudApi::sendText(from, reply);
  if (!res.ok)
    qWarning().noquote() << "Cloud webhook auto-reply to" << from
                         << "failed:" << res.error;
}

void MainWindow::applyMessageEvents(int account) {
  if (account < 0 || account >= m_accounts.size() || !m_accounts[account].ready)
    return;
  if (QWebEnginePage *page = pageOf(m_accounts[account]))
    page->runJavaScript(LocalApi::isConfigured() && LocalApi::isEventsEnabled()
                            ? MessageEvents::startScript(m_accounts[account].name)
                            : MessageEvents::stopScript());
}

void MainWindow::applyMessageEvents() {
  for (int i = 0; i < m_accounts.size(); ++i)
    applyMessageEvents(i);
}

void MainWindow::startLocalApi() {
  if (!m_localApi)
    return;
  applyMessageEvents();
  if (!LocalApi::isConfigured()) {
    m_localApi->stop();
    return;
  }
  QString error;
  if (m_localApi->start(&error)) {
    qInfo().noquote() << "Local API listening on"
                      << LocalApi::bindAddress() + ':' +
                             QString::number(m_localApi->listeningPort());
  } else {
    qWarning().noquote() << "Local API could not start:" << error;
    showNotification(QApplication::applicationDisplayName(),
                     tr("The local API could not start: %1").arg(error));
  }
}

void MainWindow::sendAttachmentViaWeb(const QString &number,
                                      const QString &path,
                                      const QString &caption) {
  if (!m_webEngine || !m_webEngine->page()) {
    showNotification(QApplication::applicationDisplayName(),
                     tr("No WhatsApp window is open"));
    return;
  }
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    showNotification(QApplication::applicationDisplayName(),
                     tr("Could not read the file to send: %1").arg(path));
    return;
  }
  const QByteArray bytes = f.readAll();
  f.close();
  // Mirror the CLI cap: the bytes ride into the page (base64 in sessionStorage,
  // which survives the navigation that opens the chat), so keep it small.
  constexpr qint64 kMaxWebAttachmentBytes = 3 * 1024 * 1024;
  if (bytes.size() > kMaxWebAttachmentBytes) {
    showNotification(QApplication::applicationDisplayName(),
                     tr("The file is too large to send over the web backend."));
    return;
  }

  QJsonObject job;
  job["number"] = number;
  job["name"] = QFileInfo(path).fileName();
  job["mime"] = QMimeDatabase().mimeTypeForFile(path).name();
  job["b64"] = QString::fromLatin1(bytes.toBase64());
  job["caption"] = caption;
  const QString jobJson =
      QString::fromUtf8(QJsonDocument(job).toJson(QJsonDocument::Compact));

  // Store the job (a JS object literal — JSON is valid JS), then open the chat
  // via the deep link. The reload keeps sessionStorage, so the attachment
  // sender script injected on the next load finds the job and completes it.
  // `number` is digits-only (parseRecipient normalises it), so a plain quoted
  // literal is safe.
  const QString js =
      QStringLiteral("(function(){try{var job=%1;"
                     "sessionStorage.setItem('whatlyAttachJob',"
                     "JSON.stringify(job));"
                     "window.location.href='https://web.whatsapp.com/send?phone='"
                     "+'%2';}catch(e){console.error('whatly attach: '+e);}})();")
          .arg(jobJson, number);
  m_webEngine->page()->runJavaScript(js);
}

// ── Chat / URL helpers ────────────────────────────────────────────────────────

void MainWindow::loadSchemaUrl(const QString &arg) {
  const DeepLinkAction action = parseDeepLink(arg);
  if (action.type == DeepLinkAction::Invite) {
    openGroupInvite(action.inviteCode);
    return;
  }
  if (action.type == DeepLinkAction::Send) {
    show();
    raise();
    activateWindow();
    triggerNewChat(action.phone, action.text);
  }
}

// WhatsApp Web only opens a group invite when a link carrying its
// chat.whatsapp.com href is clicked inside the page; navigating there or hitting
// an /accept route does nothing. So synthesise such a link and click it, which
// pops up WhatsApp's own "Join group" preview (verified live for issue #186).
// The code is validated to [A-Za-z0-9._-] by inviteCodeFromUrl, so embedding it
// in the script is safe.
void MainWindow::openGroupInvite(const QString &code) {
  if (code.isEmpty() || !m_webEngine || !m_webEngine->page())
    return;
  const QString js = QStringLiteral(
      "(function(){"
      "  var a=document.createElement('a');"
      "  a.href='https://chat.whatsapp.com/%1';"
      "  a.rel='noopener';"
      "  a.style.display='none';"
      "  document.body.appendChild(a);"
      "  a.dispatchEvent(new MouseEvent('click',"
      "    {bubbles:true,cancelable:true,view:window}));"
      "  setTimeout(function(){a.remove();},0);"
      "})();")
      .arg(code);
  m_webEngine->page()->runJavaScript(js);
}

void MainWindow::showQuickCompose() {
  // Don't even open the quick-compose box while locked (issue #41): the send
  // would be refused anyway, and the box should not appear over the lock screen.
  if (m_lockWidget && m_lockWidget->getIsLocked()) {
    showNotification(QApplication::applicationDisplayName(),
                     tr("Whatly is locked. Unlock it to send messages."));
    return;
  }
  if (!m_quickCompose) {
    m_quickCompose = new QuickCompose(nullptr);
    connect(m_quickCompose, &QuickCompose::submitted, this,
            [this](const QString &recipient, const QString &message) {
              // Reuse the web-send path: it parses a number vs a name and injects
              // into the running session, so it works with the window hidden.
              Messaging::SendCommand cmd;
              cmd.backend = Messaging::Backend::Web;
              cmd.to = recipient;
              cmd.message = message;
              commandSend(cmd);
            });
  }
  m_quickCompose->popUp();
}

void MainWindow::newChat() {
  bool ok;
  QString phoneNumber = QInputDialog::getText(
      this, tr("New Chat"),
      tr("Enter a valid WhatsApp number with country code (ex- +91XXXXXXXXXX)"),
      QLineEdit::Normal, "", &ok);
  if (ok)
    triggerNewChat(phoneNumber, "");
}

void MainWindow::triggerNewChat(const QString &phone, const QString &text) {
  static QString phoneStr, textStr;
  m_webEngine->page()->runJavaScript(
      "openNewChatWhatlyDefined()",
      [this, phone, text](const QVariant &result) {
        if (result.toString().contains("true")) {
          m_webEngine->page()->runJavaScript(
              QString("openNewChatWhatly(\"%1\",\"%2\")").arg(phone, text));
        } else {
          phoneStr = phone.isEmpty() ? "" : "phone=" + phone;
          textStr = text.isEmpty() ? "" : "text=" + text;
          m_webEngine->page()->load(
              QUrl("https://web.whatsapp.com/send?" + phoneStr + "&" +
                   textStr));
        }
        alreadyRunning();
      });
}

// PASTE the image (a ClipboardEvent carrying the File — the hidden file-input
// path attaches the image but loses the caption), which opens the media editor
// with the caption already set; then click Send with a full pointer sequence.
QString MainWindow::attachmentSenderScriptSource() {
  return WaSelectors::withPage(QString::fromLatin1(R"JS(
(function () {
  'use strict';
  if (window.__whatlyAttachReady) return;
  window.__whatlyAttachReady = true;
  var KEY = 'whatlyAttachJob';

  var wa = __WA__;
  var composer = function () { return wa.lastBox(); };
  var editorSendButton = wa.previewSendButton, press = wa.press;
  function toFile(b64, name, mime) {
    var bin = atob(b64);
    var arr = new Uint8Array(bin.length);
    for (var i = 0; i < bin.length; i++) arr[i] = bin.charCodeAt(i);
    return new File([arr], name || 'file', { type: mime || 'application/octet-stream' });
  }

  function process() {
    var raw;
    try { raw = sessionStorage.getItem(KEY); } catch (e) { return; }
    if (!raw) return;
    var job;
    try { job = JSON.parse(raw); } catch (e) {
      try { sessionStorage.removeItem(KEY); } catch (e2) {}
      return;
    }
    // Exactly one run, ever, per page: without this the caption was typed on
    // every tick / every re-entry and went out as a runaway text message.
    if (window.__whatlyAttachActive) return;
    window.__whatlyAttachActive = true;
    var deadline = job.deadline || (Date.now() + 60000);
    var captioned = false, pasted = false, done = false;
    var presses = 0, pressedAt = 0;
    var finish = function () {
      if (done) return;
      done = true;
      clearInterval(timer);
      try { sessionStorage.removeItem(KEY); } catch (e) {}
    };
    var timer = setInterval(function () {
      try {
        if (Date.now() > deadline) { finish(); return; }
        var comp = composer();
        // Wait until the chat is open. Once the file is pasted the preview may
        // cover the composer, so it is no longer required.
        if (!comp && !pasted) return;
        // 1) Caption FIRST, into the composer. WhatsApp Web's caption editor is
        //    React/Lexical-controlled: injecting into the media preview's own
        //    field does not update its state (the caption is dropped, or goes
        //    out as a separate message). Typing into the composer and THEN
        //    pasting the image keeps the text as the media caption. Verified
        //    live over the remote debugger.
        if (job.caption && !captioned) {
          comp.focus();
          try { document.execCommand('insertText', false, job.caption); } catch (e) {}
          captioned = true;
          return;
        }
        // 2) Paste the image as a File (a ClipboardEvent, NOT the file input):
        //    this opens the media editor with the caption already in place.
        if (!pasted) {
          var dt = new DataTransfer();
          dt.items.add(toFile(job.b64, job.name, job.mime));
          comp.focus();
          comp.dispatchEvent(new ClipboardEvent('paste',
            { clipboardData: dt, bubbles: true, cancelable: true }));
          pasted = true;
          return; // let the media editor render
        }
        // 3) Press the PREVIEW's Send, never the composer's, which would fire
        //    the caption as a separate text message. The preview closing is what
        //    confirms the press; while it stays open, try again.
        var btn = editorSendButton();
        if (!btn) {
          if (presses) finish();
          return;
        }
        if (Date.now() - pressedAt < 3000) return;
        if (presses >= 5) { finish(); return; }
        presses++;
        pressedAt = Date.now();
        press(btn);
      } catch (e) { /* keep trying until the deadline */ }
    }, 600);
  }

  // Poll for the job (it may be set just before or after this script loads);
  // process() self-guards so only one run ever starts.
  var boot = setInterval(function () {
    try { if (sessionStorage.getItem(KEY)) { clearInterval(boot); process(); } }
    catch (e) {}
  }, 500);
  setTimeout(function () { try { clearInterval(boot); } catch (e) {} }, 20000);
})();
)JS"));
}

// The page-side automation for `--send` to a contact/group by name (or a group
// id). Injected on every load; a no-op until a job appears in sessionStorage
// under 'whatlyNameJob'. It opens the target chat, then types the text and
// sends. Best-effort and defensive — it aborts rather than send to the wrong
// chat, and reports the outcome over the bridge so C++ can notify the user.
// NOTE: written against current WhatsApp Web selectors but NOT yet verified
// live; treat as work-in-progress.
QString MainWindow::nameSenderScriptSource() {
  return WaSelectors::withPage(QString::fromLatin1(R"JS(
(function () {
  'use strict';
  if (window.__whatlyNameReady) return;
  window.__whatlyNameReady = true;
  var KEY = 'whatlyNameJob';

  function report(id, ok, err) {
    try {
      if (window.__whatlyBridge && window.__whatlyBridge.scheduledMessageResult)
        window.__whatlyBridge.scheduledMessageResult(String(id || 'name'), !!ok, String(err || ''));
    } catch (e) { /* bridge not ready; C++ falls back to an optimistic notice */ }
  }
  var wa = __WA__;
  var composer = function () { return wa.lastBox(); };
  var vis = wa.vis, searchBox = wa.searchBox, sendButton = wa.sendButton;
  var editorSendButton = wa.previewSendButton, press = wa.press;
  function norm(s) { return (s || '').replace(/\s+/g, ' ').trim().toLowerCase(); }

  function setText(el, text) {
    el.focus();
    // A React-controlled <input> ignores execCommand; drive its native value
    // setter then fire 'input'. A contenteditable field uses execCommand.
    if (el.tagName === 'INPUT' || el.tagName === 'TEXTAREA') {
      var proto = el.tagName === 'INPUT'
        ? window.HTMLInputElement.prototype : window.HTMLTextAreaElement.prototype;
      try {
        Object.getOwnPropertyDescriptor(proto, 'value').set.call(el, text);
      } catch (e) { el.value = text; }
      el.dispatchEvent(new Event('input', { bubbles: true }));
    } else {
      try { document.execCommand('selectAll', false, null); } catch (e) {}
      try { document.execCommand('insertText', false, text); } catch (e) {}
      el.dispatchEvent(new InputEvent('input', { bubbles: true }));
    }
  }
  // A chat row in the side list; its visible title lives in a span[title].
  // Current WhatsApp Web marks rows with role="row" (older builds: "listitem").
  function matchingResult(query) {
    var rows = [].slice.call(document.querySelectorAll(
      '#pane-side [role="row"], #side [role="row"],'
      + '#pane-side [role="listitem"], #side [role="listitem"]')).filter(vis);
    for (var i = 0; i < rows.length; i++) {
      var t = rows[i].querySelector('span[title]');
      if (t && norm(t.getAttribute('title') || t.textContent) === query)
        return rows[i];
    }
    return null;
  }
  function clickRow(row) {
    var target = row.querySelector('span[title]') || row;
    var r = target.getBoundingClientRect();
    var cx = r.left + r.width / 2, cy = r.top + r.height / 2;
    ['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'click'].forEach(function (type) {
      var Ev = type.indexOf('pointer') === 0 ? PointerEvent : MouseEvent;
      try {
        target.dispatchEvent(new Ev(type, { bubbles: true, cancelable: true,
          clientX: cx, clientY: cy, button: 0 }));
      } catch (e) {}
    });
  }
  // Resolve a group id to its display title through WhatsApp Web's internal
  // module loader (Meta's require(), not webpack), verified live:
  // require('WAWebChatCollection').ChatCollection.get(jid).formattedTitle.
  // The by-name search path then opens it like any other chat — far more robust
  // than driving an internal "open chat" action. Returns '' if unavailable.
  function groupTitleForId(id) {
    try {
      if (typeof window.require !== 'function') return '';
      var jid = id.indexOf('@') === -1 ? (id + '@g.us') : id;
      var mod = window.require('WAWebChatCollection');
      var CC = mod && mod.ChatCollection;
      if (!CC || !CC.get) return '';
      var chat = CC.get(jid);
      return chat ? (chat.formattedTitle || chat.name || '') : '';
    } catch (e) { return ''; }
  }
  function toFile(b64, name, mime) {
    var bin = atob(b64);
    var arr = new Uint8Array(bin.length);
    for (var i = 0; i < bin.length; i++) arr[i] = bin.charCodeAt(i);
    return new File([arr], name || 'file', { type: mime || 'application/octet-stream' });
  }

  function process() {
    var raw;
    try { raw = sessionStorage.getItem(KEY); } catch (e) { return; }
    if (!raw) return;
    if (window.__whatlyNameActive) return;
    window.__whatlyNameActive = true;
    var job;
    try { job = JSON.parse(raw); } catch (e) {
      try { sessionStorage.removeItem(KEY); } catch (e2) {}
      return;
    }
    var deadline = job.deadline || (Date.now() + 45000);
    var query = norm(job.query);      // normalised title, for the exact match
    var searchText = job.query;       // what we type into the search box
    var opened = false, searched = false, groupTried = false, typed = false, done = false;
    var captioned = false, pasted = false; // attachment sub-steps
    var presses = 0, pressedAt = 0;
    var finish = function (ok, err) {
      if (done) return;
      done = true;
      clearInterval(timer);
      try { sessionStorage.removeItem(KEY); } catch (e) {}
      // Release the guard so a later --send (same page, no reload) is picked up.
      window.__whatlyNameActive = false;
      report(job.id, ok, err);
    };

    var timer = setInterval(function () {
      try {
        if (Date.now() > deadline) {
          finish(false, 'timeout: no exact match for "' + (job.query || '') + '"');
          return;
        }
        // Phase A: open the target chat.
        if (!opened) {
          // A group id: resolve it to its title once, then fall through to the
          // same exact-title search used for a name.
          if (job.kind === 'groupid' && !groupTried) {
            groupTried = true;
            var title = groupTitleForId(job.query);
            if (!title) {
              finish(false, 'could not resolve the group id (open WhatsApp Web '
                          + 'fully first, or send by the group name)');
              return;
            }
            searchText = title;
            query = norm(title);
          }
          var box = searchBox();
          if (!box) return; // side panel not ready yet
          if (!searched) { setText(box, searchText); searched = true; return; }
          var row = matchingResult(query);
          if (!row) return; // keep waiting for an EXACT match until the deadline
          clickRow(row);
          opened = true;
          return; // let the conversation open
        }
        // Phase B: the chat is open once its composer is present.
        var comp = composer();
        // The attachment preview may cover it, so not required after the paste.
        if (!comp && !pasted) return;
        // The chat that was open before stays up for a moment after the click,
        // with a composer of its own: never type into that one.
        if (!typed && !captioned && !pasted) {
          var shown = norm(wa.chatName());
          if (shown ? shown !== query : job.exact) return;
        }

        // B2: attachment. Same caption-first, paste-as-File, send-from-the-media
        // -EDITOR choreography as the attachment sender (verified live there): a
        // caption typed into the composer stays attached to the media, and
        // only pressing the preview's own Send avoids firing the composer's.
        if (job.attach && job.attach.b64) {
          if (job.text && !captioned) {
            try { wa.type(comp, job.text); } catch (e) {}
            captioned = true;
            return;
          }
          if (!pasted) {
            var dt = new DataTransfer();
            dt.items.add(toFile(job.attach.b64, job.attach.name, job.attach.mime));
            comp.focus();
            comp.dispatchEvent(new ClipboardEvent('paste',
              { clipboardData: dt, bubbles: true, cancelable: true }));
            pasted = true;
            return; // let the media editor render
          }
          // The preview closing confirms the press; while it stays open, retry.
          var abtn = editorSendButton();
          if (!abtn) {
            if (presses) finish(true, '');
            return;
          }
          if (Date.now() - pressedAt < 3000) return;
          if (presses >= 5) {
            finish(false, 'the attachment preview did not send');
            return;
          }
          presses++;
          pressedAt = Date.now();
          press(abtn);
          return;
        }

        // B1: plain text. Type it then send.
        if (job.text && !typed) {
          // The user approved this exact text: never send it glued to a draft.
          if (job.exact && (comp.textContent || '').trim()) {
            finish(false, 'draft');
            return;
          }
          try { wa.type(comp, job.text); } catch (e) {}
          typed = true;
          return;
        }
        // All in one line, it is not the text that was asked for.
        if (!presses && /\S\s*\n\s*\S/.test(job.text || '') &&
            comp && comp.innerText.trim().indexOf('\n') < 0) {
          finish(false, 'the line breaks were lost, so it was not sent');
          return;
        }
        var btn = sendButton();
        if (!btn) return;
        press(btn);
        setTimeout(function () { finish(true, ''); }, 400);
      } catch (e) { /* keep trying until the deadline */ }
    }, 700);
  }

  // Poll indefinitely: unlike the scheduled/attachment senders (which navigate,
  // so a fresh script re-injects on reload), a by-name send leaves its job in
  // sessionStorage on the ALREADY-loaded page — which may be hours old. A run
  // clears __whatlyNameActive on finish, so back-to-back sends are handled.
  setInterval(function () {
    try {
      if (sessionStorage.getItem(KEY) && !window.__whatlyNameActive) process();
    } catch (e) {}
  }, 500);
})();
)JS"));
}

// Watches the open conversation for NEW incoming messages and reports each over
// the bridge (window.__whatlyBridge.incomingMessage). Best-effort and defensive:
// current WhatsApp Web obfuscates its class names (no more .message-in), so
// direction is read from bubble position — an incoming bubble sits left of the
// conversation's centre, an outgoing one right. Messages already on screen are
// baselined so history is never replayed, and a bulk insertion (a chat switch)
// re-baselines instead of replying. Verified live against current WhatsApp Web.
QString MainWindow::autoReplyObserverScriptSource() {
  return QString::fromLatin1(R"JS(
(function () {
  'use strict';
  if (window.__whatlyAutoReplyReady) return;
  window.__whatlyAutoReplyReady = true;
  var ROW = 'div[role="row"]';
  var seen = Object.create(null);

  function textSpan(r) {
    return r.querySelector('.selectable-text.copyable-text, span.selectable-text');
  }
  function keyOf(r) {
    var e = r.querySelector('[data-id]') || r;
    return e.getAttribute('data-id') || (r.textContent || '').slice(0, 80);
  }
  function isIncoming(r) {
    // Left of the conversation centre => incoming; right => our own message.
    var main = document.querySelector('#main');
    var t = textSpan(r);
    if (!main || !t) return false;
    var mr = main.getBoundingClientRect();
    var br = t.getBoundingClientRect();
    return (br.left + br.width / 2) < (mr.left + mr.width / 2);
  }
  function markSeen() {
    try {
      var rows = document.querySelectorAll('#main ' + ROW);
      for (var i = 0; i < rows.length; i++) seen[keyOf(rows[i])] = 1;
    } catch (e) {}
  }
  function report(text) {
    try {
      if (text && window.__whatlyBridge && window.__whatlyBridge.incomingMessage)
        window.__whatlyBridge.incomingMessage(String(text));
    } catch (e) {}
  }

  markSeen(); // baseline: never reply to messages already on screen

  var mo = new MutationObserver(function (muts) {
    try {
      var rows = [];
      muts.forEach(function (m) {
        for (var i = 0; i < m.addedNodes.length; i++) {
          var n = m.addedNodes[i];
          if (n.nodeType !== 1) continue;
          if (n.matches && n.matches(ROW)) rows.push(n);
          if (n.querySelectorAll) {
            var inner = n.querySelectorAll(ROW);
            for (var j = 0; j < inner.length; j++) rows.push(inner[j]);
          }
        }
      });
      var msgs = rows.filter(function (r) { var t = textSpan(r); return t && t.innerText.trim(); });
      if (!msgs.length) return;
      // A burst is a chat being loaded/switched, not live traffic: re-baseline.
      if (msgs.length > 3) { markSeen(); return; }
      for (var k = 0; k < msgs.length; k++) {
        var key = keyOf(msgs[k]);
        if (seen[key]) continue;
        seen[key] = 1;
        if (isIncoming(msgs[k]))
          report(textSpan(msgs[k]).innerText.trim());
      }
    } catch (e) {}
  });
  try {
    mo.observe(document.body, { childList: true, subtree: true });
  } catch (e) {}
})();
)JS");
}

void MainWindow::handleIncomingMessage(const QString &text) {
  const QString reply = AutoReply::replyFor(text);
  if (reply.isEmpty() || !m_webEngine || !m_webEngine->page())
    return;
  // Type the reply into the open conversation's composer and press Send. Reuses
  // the same composer-insert + pointer-press technique as the other senders.
  static const QString kTemplate = WaSelectors::withPage(QString::fromLatin1(R"JS(
(function () {
  'use strict';
  try {
    var TEXT = %1;
    var wa = __WA__, box = wa.lastBox();
    if (!box) return;
    box.focus();
    document.execCommand('insertText', false, TEXT);
    setTimeout(function () {
      var btn = wa.sendButton();
      if (btn) wa.press(btn);
    }, 250);
  } catch (e) { /* never break the page */ }
})();
)JS"));
  // Encode the reply as a safe JS string literal via JSON.
  const QString literal = QString::fromUtf8(
      QJsonDocument(QJsonArray{reply}).toJson(QJsonDocument::Compact));
  // literal is ["reply"]; take the element to get a quoted JS string.
  const QString jsStr =
      literal.mid(1, literal.size() - 2); // strip [ ]
  m_webEngine->page()->runJavaScript(kTemplate.arg(jsStr));
}
