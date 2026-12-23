#include "mediatest.h"
#include "settingsmanager.h"
#include "webenginepage.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <QWebEnginePermission>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineView>

using Permission = QWebEnginePermission::PermissionType;

// The user said no to WhatsApp, perhaps long ago: a test that passes here would
// then be misleading.
static bool deniedToWhatsApp(std::initializer_list<Permission> types) {
  QSettings &s = SettingsManager::instance().settings();
  for (Permission t : types) {
    const QVariant v = s.value(QStringLiteral("permissions/%1").arg(int(t)));
    if (v.isValid() && !v.toBool())
      return true;
  }
  return false;
}

MediaTestDialog::MediaTestDialog(QWidget *parent) : QDialog(parent) {
  setWindowTitle(tr("Test camera, microphone and screen"));
  resize(560, 640);
  auto *profile = new QWebEngineProfile(this); // off the record
  auto *view = new QWebEngineView(this);
  m_page = new QWebEnginePage(profile, view);
  view->setPage(m_page);
  view->setContextMenuPolicy(Qt::NoContextMenu);
  m_page->settings()->setAttribute(QWebEngineSettings::ScreenCaptureEnabled, true);
  m_page->settings()->setAttribute(
      QWebEngineSettings::PlaybackRequiresUserGesture, false);
  // Opening this dialog and pressing a test is the permission.
  connect(m_page, &QWebEnginePage::permissionRequested, this,
          [](QWebEnginePermission p) {
            switch (p.permissionType()) {
            case Permission::MediaAudioCapture:
            case Permission::MediaVideoCapture:
            case Permission::DesktopVideoCapture:
              p.grant();
              break;
            default:
              p.deny();
            }
          });
  connect(m_page, &QWebEnginePage::desktopMediaRequested, this,
          [this](const QWebEngineDesktopMediaRequest &request) {
            WebEnginePage::chooseDesktopMedia(request, this);
          });
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(view);
  // Media capture needs a secure origin. This one cannot exist.
  m_page->setHtml(html(), QUrl(QStringLiteral("https://whatly.invalid/")));
}

QString MediaTestDialog::html() {
  const QJsonObject text{
      {"camera", tr("Test camera")},
      {"mic", tr("Test microphone")},
      {"speaker", tr("Test speakers")},
      {"screen", tr("Test screen sharing")},
      {"stop", tr("Stop")},
      {"works", tr("It works.")},
      {"speak", tr("Speak: the bar should move.")},
      {"listen", tr("You should hear a sound.")},
      {"missing", tr("Nothing was found. Check that it is connected.")},
      {"refused", tr("Access was refused.")},
      {"busy", tr("Another program may be using it.")},
      {"silent", tr("It is on, but nothing is arriving. Check that it is not "
                    "muted or covered.")},
      {"failed", tr("It did not work: %1")},
      {"denied", tr("WhatsApp is not allowed to use it. Change that in "
                    "Settings, Permissions.")},
      {"privacy", tr("Nothing is recorded or sent.")}};
  const QJsonObject denied{
      {"camera", deniedToWhatsApp({Permission::MediaVideoCapture,
                                   Permission::MediaAudioVideoCapture})},
      {"mic", deniedToWhatsApp({Permission::MediaAudioCapture,
                                Permission::MediaAudioVideoCapture})},
      {"screen", deniedToWhatsApp({Permission::DesktopVideoCapture,
                                   Permission::DesktopAudioVideoCapture})}};
  const auto json = [](const QJsonObject &o) {
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact))
        .replace(QLatin1Char('<'), QLatin1String("\\u003c"));
  };
  QString page = QStringLiteral(R"HTML(<!DOCTYPE html><meta charset="utf-8"><style>
:root{color-scheme:light dark}body{font:14px system-ui,sans-serif;margin:16px}
section{margin:0 0 18px}button{font:inherit;padding:6px 12px}select{font:inherit;max-width:260px;margin:0 8px}
video{display:block;width:100%;max-height:200px;background:#000;margin-top:8px}video:not(.on){display:none}
meter{display:block;width:100%;height:18px;margin-top:8px}p{margin:6px 0;min-height:1.2em}
.ok{color:#0a7d38}.bad{color:#c62828}@media(prefers-color-scheme:dark){.ok{color:#5fd38d}.bad{color:#ff8a80}}
</style><body><script>
'use strict';
const T = __TEXT__, DENIED = __DENIED__, live = {};
const add = (parent, tag, props) => parent.appendChild(Object.assign(document.createElement(tag), props));
const ui = {};
for (const k of ['camera', 'mic', 'speaker', 'screen']) {
  const s = add(document.body, 'section', {id: k}), u = ui[k] = {};
  u.button = add(s, 'button', {textContent: T[k], onclick: () => live[k] ? stop(k) : start(k)});
  if (k !== 'screen') { u.select = add(s, 'select', {hidden: true, onchange: () => { if (live[k]) { stop(k); start(k); } }}); }
  if (k === 'camera' || k === 'screen') u.video = add(s, 'video', {muted: true, autoplay: true, playsInline: true});
  if (k === 'mic') u.meter = add(s, 'meter', {min: 0, max: 1, value: 0});
  u.status = add(s, 'p', {});
  u.status.setAttribute('role', 'status');
}
add(document.body, 'p', {textContent: T.privacy});

function say(k, text, cls) {
  const u = ui[k].status;
  u.className = cls || '';
  u.textContent = text + (DENIED[k] ? ' ' + T.denied : '');
}
function stop(k) {
  const l = live[k];
  delete live[k];
  if (!l) return;
  clearInterval(l.timer);
  if (l.stream) l.stream.getTracks().forEach(t => t.stop());
  if (l.ctx) l.ctx.close();
  ui[k].button.textContent = T[k];
  if (ui[k].video) { ui[k].video.srcObject = null; ui[k].video.classList.remove('on'); }
  if (ui[k].meter) ui[k].meter.value = 0;
}
function why(e) {
  if (e.name === 'NotFoundError' || e.name === 'OverconstrainedError') return T.missing;
  if (e.name === 'NotAllowedError' || e.name === 'SecurityError') return T.refused;
  if (e.name === 'NotReadableError' || e.name === 'AbortError') return T.busy;
  return T.failed.replace('%1', () => e.name + ' ' + e.message);
}
// Names are only given once access has been granted.
async function fill() {
  const all = await navigator.mediaDevices.enumerateDevices();
  for (const [k, kind] of [['camera', 'videoinput'], ['mic', 'audioinput'], ['speaker', 'audiooutput']]) {
    const s = ui[k].select, old = s.value, list = all.filter(d => d.kind === kind && d.label);
    s.replaceChildren(...list.map(d => new Option(d.label, d.deviceId)));
    if (list.some(d => d.deviceId === old)) s.value = old;
    s.hidden = list.length < 2;
  }
}
const wanted = k => ui[k].select.value ? {deviceId: {exact: ui[k].select.value}} : true;

async function start(k) {
  const l = live[k] = {}, u = ui[k];
  u.button.textContent = T.stop;
  say(k, '');
  try {
    if (k === 'speaker') {
      l.ctx = new AudioContext();
      if (u.select.value && l.ctx.setSinkId) await l.ctx.setSinkId(u.select.value);
      const o = l.ctx.createOscillator(), g = l.ctx.createGain();
      g.gain.value = 0.2; o.frequency.value = 660;
      o.connect(g).connect(l.ctx.destination);
      o.start(); o.stop(l.ctx.currentTime + 1);
      o.onended = () => { if (live[k] === l) stop(k); };
      say(k, T.listen);
      return;
    }
    const stream = k === 'screen' ? await navigator.mediaDevices.getDisplayMedia({video: true})
      : await navigator.mediaDevices.getUserMedia(k === 'mic' ? {audio: wanted(k)} : {video: wanted(k)});
    if (live[k] !== l) { stream.getTracks().forEach(t => t.stop()); return; }
    l.stream = stream;
    const track = stream.getTracks()[0];
    track.onended = () => { if (live[k] === l) stop(k); };
    if (k !== 'screen') fill().catch(() => {});
    const until = Date.now() + 6000; let heard = false, late = false;
    if (k === 'mic') {
      l.ctx = new AudioContext();
      // The last two thirds of a second, so that a slow timer misses nothing.
      const a = l.ctx.createAnalyser();
      a.fftSize = 32768;
      const d = new Float32Array(a.fftSize);
      const loudest = x => x.reduce((m, v) => Math.max(m, Math.abs(v)), 0);
      l.ctx.createMediaStreamSource(stream).connect(a);
      say(k, T.speak);
      l.timer = setInterval(() => {
        a.getFloatTimeDomainData(d);
        u.meter.value = Math.min(1, Math.sqrt(loudest(d.subarray(-6000))));
        if (!heard && loudest(d) > 0.02) { heard = true; say(k, T.works, 'ok'); }
        else if (!heard && !late && Date.now() > until) { late = true; say(k, T.silent, 'bad'); }
      }, 100);
    } else {
      u.video.srcObject = stream;
      u.video.classList.add('on');
      l.timer = setInterval(() => {
        if (u.video.videoWidth) { clearInterval(l.timer); say(k, T.works + ' ' + u.video.videoWidth + ' × ' + u.video.videoHeight, 'ok'); }
        else if (!late && Date.now() > until) { late = true; say(k, T.silent, 'bad'); }
      }, 100);
    }
  } catch (e) {
    if (live[k] !== l) return;
    stop(k);
    say(k, why(e), 'bad');
  }
}
fill().catch(() => {});
</script>)HTML");
  page.replace(QLatin1String("__TEXT__"), json(text));
  page.replace(QLatin1String("__DENIED__"), json(denied));
  return page;
}
