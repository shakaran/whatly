#include "voicenotes.h"
#include "mediafetch.h"
#include "transcriber.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QTimer>
#include <QWebEnginePage>

static QString js(const QString &s) {
  const QString a = QString::fromUtf8(
      QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact));
  return a.mid(1, a.size() - 2);
}

QString VoiceNotes::buttonsScript() {
  return QStringLiteral(R"JS(
(function () {
  if (window.__whatlyVoice) {
    window.__whatlyVoice.on = true;
    return window.__whatlyVoice.scan();
  }
  var LABEL = %1, timer = null;
  var api = window.__whatlyVoice = { on: true, state: new Map() };

  function draw(row, id) {
    var old = row.querySelector('.whatly-voice');
    if (old) old.remove();
    var s = api.state.get(id), box;
    if (s && s.kind !== 'failed') {
      box = document.createElement('div');
      box.textContent = s.text;
      box.setAttribute('role', 'status');
      box.setAttribute('dir', 'auto');
      box.style.cssText = 'user-select:text;white-space:pre-wrap;overflow-wrap:anywhere;' +
        (s.kind === 'busy' ? 'opacity:.7' : '');
    } else {
      box = document.createElement('div');
      var b = document.createElement('button');
      b.type = 'button';
      b.textContent = LABEL;
      b.style.cssText = 'border:0;background:none;padding:2px 0;color:inherit;' +
        'font:inherit;text-decoration:underline;cursor:pointer';
      b.onclick = function (e) {
        e.stopPropagation();
        console.log('WHATLY_TRANSCRIBE ' + id);
      };
      box.appendChild(b);
      if (s) box.append(' ', s.text);
    }
    box.className = 'whatly-voice';
    box.style.cssText += ';font-size:13px;line-height:18px;max-width:65%;padding:2px 12px 6px;' +
      'color:var(--WDS-content-default,inherit);box-sizing:border-box;' +
      (row.__whatlyMine ? 'margin-left:auto;text-align:end' : 'margin-right:auto');
    row.appendChild(box);
  }

  api.scan = function () {
    if (!api.on) return;
    var rows = [].filter.call(document.querySelectorAll('#main [data-id]'), function (r) {
      return r.__whatlyVoice !== r.getAttribute('data-id');
    });
    if (!rows.length) return;
    var notes = {};
    try {
      window.require('WAWebChatCollection').ChatCollection.getModelsArray()
        .forEach(function (c) {
          c.msgs.getModelsArray().forEach(function (m) {
            if (!m.id) return;
            notes[m.id.id] = m;
            if (m.id._serialized) notes[m.id._serialized] = m;
          });
        });
    } catch (e) { return; }
    rows.forEach(function (r) {
      var id = r.getAttribute('data-id'), stale = r.querySelector('.whatly-voice');
      if (stale) stale.remove();
      if (!notes[id]) return; // not loaded yet: looked at again the next time
      r.__whatlyVoice = id;
      if (notes[id].type !== 'ptt') return;
      r.__whatlyMine = !!notes[id].id.fromMe;
      draw(r, id);
    });
  };
  api.show = function (id, kind, text) {
    api.state.set(id, { kind: kind, text: text });
    [].forEach.call(document.querySelectorAll('#main [data-id]'), function (r) {
      if (api.on && r.getAttribute('data-id') === id && r.__whatlyVoice === id) draw(r, id);
    });
  };
  api.hide = function () {
    api.on = false;
    [].forEach.call(document.querySelectorAll('.whatly-voice'), function (b) {
      b.parentNode.__whatlyVoice = null;
      b.remove();
    });
  };
  new MutationObserver(function () {
    if (api.on && !timer)
      timer = setTimeout(function () { timer = null; api.scan(); }, 300);
  }).observe(document.body, { childList: true, subtree: true });
  api.scan();
})();
)JS")
      .arg(js(tr("Transcribe")));
}

QString VoiceNotes::hideScript() {
  return QStringLiteral("if (window.__whatlyVoice) window.__whatlyVoice.hide();");
}

QString VoiceNotes::showScript(const QString &messageId, const QString &kind,
                               const QString &text) {
  return QStringLiteral("if (window.__whatlyVoice) window.__whatlyVoice.show(%1, %2, %3);")
      .arg(js(messageId), js(kind), js(text));
}

QString VoiceNotes::audioScript(const QString &messageId) {
  return QStringLiteral(R"JS(
(function () {
  %1
  var out = window.__whatlyAudio = { data: '' }, note = whatlyMessage(%2);
  (async function () {
    if (note && note.duration > %3) return '?';
    var raw = atob(await whatlyFetch(note)), bytes = new Uint8Array(raw.length);
    for (var i = 0; i < raw.length; i++) bytes[i] = raw.charCodeAt(i);
    // Decoding also brings it to this sample rate.
    var audio = await new OfflineAudioContext(1, 1, %4).decodeAudioData(bytes.buffer);
    if (audio.duration > %3) return '?';
    var left = audio.getChannelData(0);
    var right = audio.getChannelData(audio.numberOfChannels > 1 ? 1 : 0);
    var pcm = new DataView(new ArrayBuffer(left.length * 2));
    for (i = 0; i < left.length; i++)
      pcm.setInt16(i * 2, Math.max(-1, Math.min(1, (left[i] + right[i]) / 2)) * 32767, true);
    return await new Promise(function (ok, no) {
      var r = new FileReader();
      r.onload = function () { ok(r.result.slice(r.result.indexOf(',') + 1)); };
      r.onerror = no;
      r.readAsDataURL(new Blob([pcm.buffer]));
    });
  })().then(function (d) { out.data = d || '!'; }, function () { out.data = '!'; });
})();
)JS")
      .arg(MediaFetch::jsFunction() + MediaFetch::findFunction(), js(messageId))
      .arg(Speech::kMaxMinutes * 60)
      .arg(Speech::kSampleRate);
}

QString VoiceNotes::takeAudioScript() {
  return QStringLiteral(R"JS(
(function () {
  var a = window.__whatlyAudio;
  if (!a) return '!';
  if (a.data) window.__whatlyAudio = null;
  return a.data;
})();
)JS");
}

VoiceNotes::VoiceNotes(QWebEnginePage *page)
    : QObject(page), m_page(page), m_transcriber(new Transcriber(this)) {
  connect(m_transcriber, &Transcriber::progress, this, [this](int percent) {
    show(QStringLiteral("busy"), tr("Transcribing… %1%").arg(percent));
  });
  connect(m_transcriber, &Transcriber::finished, this,
          [this](bool ok, const QString &text) {
            if (!ok)
              done(QStringLiteral("failed"), tr("It could not be transcribed."));
            else
              done(QStringLiteral("text"),
                   text.isEmpty() ? tr("No speech was recognised.") : text);
          });
}

void VoiceNotes::apply() {
  const bool on = Speech::isEnabled();
  if (!on) {
    m_waiting.clear();
    m_transcriber->stop();
  }
  m_page->runJavaScript(on ? buttonsScript() : hideScript());
}

void VoiceNotes::transcribe(const QString &messageId) {
  if (!Speech::isEnabled() || messageId.isEmpty() || messageId == m_current ||
      m_waiting.contains(messageId))
    return;
  m_waiting << messageId;
  m_page->runJavaScript(
      showScript(messageId, QStringLiteral("busy"), tr("Transcribing…")));
  if (m_current.isEmpty())
    next();
}

void VoiceNotes::next() {
  if (m_waiting.isEmpty())
    return;
  m_current = m_waiting.takeFirst();
  m_page->runJavaScript(audioScript(m_current));
  auto *poll = new QTimer(this);
  poll->setInterval(250);
  connect(poll, &QTimer::timeout, this, [this, poll] {
    m_page->runJavaScript(
        takeAudioScript(),
        [self = QPointer(this), poll = QPointer(poll)](const QVariant &v) {
          const QString answer = v.toString();
          if (!self || !poll || answer.isEmpty())
            return; // still downloading, or answered already
          delete poll;
          if (answer == QLatin1String("?"))
            self->done(QStringLiteral("failed"),
                       tr("It is longer than %1 minutes.").arg(Speech::kMaxMinutes));
          else if (answer == QLatin1String("!"))
            self->done(QStringLiteral("failed"), tr("It could not be downloaded."));
          else
            self->m_transcriber->start(QByteArray::fromBase64(answer.toLatin1()));
        });
  });
  poll->start();
}

void VoiceNotes::show(const QString &kind, const QString &text) {
  if (!m_current.isEmpty())
    m_page->runJavaScript(showScript(m_current, kind, text));
}

void VoiceNotes::done(const QString &kind, const QString &text) {
  show(kind, text);
  m_current.clear();
  next();
}
