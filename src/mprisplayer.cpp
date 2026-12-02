#include "mprisplayer.h"

#include "common.h"

#include <QCoreApplication>

#if defined(Q_OS_LINUX)
#include <QDBusConnection>
#endif

MprisPlayer::MprisPlayer(QObject *parent) : QObject(parent) {}

MprisPlayer::~MprisPlayer() {
#if defined(Q_OS_LINUX)
  if (m_registered && !m_serviceName.isEmpty()) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.unregisterObject(QStringLiteral("/org/mpris/MediaPlayer2"));
    bus.unregisterService(m_serviceName);
  }
#endif
}

bool MprisPlayer::tryRegister() {
#if defined(Q_OS_LINUX)
  if (m_registered)
    return true;
  QDBusConnection bus = QDBusConnection::sessionBus();
  if (!bus.isConnected())
    return false;

  new MprisRootAdaptor(this);
  new MprisPlayerAdaptor(this);

  if (!bus.registerObject(QStringLiteral("/org/mpris/MediaPlayer2"), this))
    return false;

  const QString base = QStringLiteral("org.mpris.MediaPlayer2.whatly");
  if (bus.registerService(base)) {
    m_serviceName = base;
    m_registered = true;
    return true;
  }
  const QString inst =
      base + QStringLiteral(".instance%1").arg(QCoreApplication::applicationPid());
  if (bus.registerService(inst)) {
    m_serviceName = inst;
    m_registered = true;
    return true;
  }
  bus.unregisterObject(QStringLiteral("/org/mpris/MediaPlayer2"));
  return false;
#else
  return false;
#endif
}

QString MprisPlayer::playPauseScript() {
  return QStringLiteral(R"JS(
(function () {
  'use strict';
  try {
    var els = document.querySelectorAll('audio, video');
    var playing = [];
    var playable = [];
    for (var i = 0; i < els.length; i++) {
      var el = els[i];
      if (!el.paused && !el.ended) playing.push(el);
      else if (el.currentSrc || el.src) playable.push(el);
    }
    if (playing.length > 0) {
      for (var j = 0; j < playing.length; j++) playing[j].pause();
      return 'paused';
    }
    if (playable.length > 0) {
      var last = playable[playable.length - 1];
      var p = last.play();
      if (p && typeof p.catch === 'function') p.catch(function () {});
      return 'playing';
    }
    return 'none';
  } catch (e) { return 'error'; }
})();
)JS");
}

QString MprisPlayer::pauseAllScript() {
  return QStringLiteral(R"JS(
(function () {
  'use strict';
  try {
    var els = document.querySelectorAll('audio, video');
    var count = 0;
    for (var i = 0; i < els.length; i++) {
      if (!els[i].paused) { els[i].pause(); count++; }
    }
    return count;
  } catch (e) { return 0; }
})();
)JS");
}

QString MprisPlayer::playLastScript() {
  return QStringLiteral(R"JS(
(function () {
  'use strict';
  try {
    var els = document.querySelectorAll('audio, video');
    for (var i = els.length - 1; i >= 0; i--) {
      if (els[i].paused && (els[i].currentSrc || els[i].src)) {
        var p = els[i].play();
        if (p && typeof p.catch === 'function') p.catch(function () {});
        return 'playing';
      }
    }
    return 'none';
  } catch (e) { return 'error'; }
})();
)JS");
}

#if defined(Q_OS_LINUX)
MprisRootAdaptor::MprisRootAdaptor(MprisPlayer *player)
    : QDBusAbstractAdaptor(player), m_player(player) {}

QString MprisRootAdaptor::identity() const { return kAppDisplayName; }

QString MprisRootAdaptor::desktopEntry() const { return kAppId; }

void MprisRootAdaptor::Raise() {
  if (m_player)
    emit m_player->raiseRequested();
}

MprisPlayerAdaptor::MprisPlayerAdaptor(MprisPlayer *player)
    : QDBusAbstractAdaptor(player), m_player(player) {}

void MprisPlayerAdaptor::Play() {
  if (m_player)
    emit m_player->playRequested();
}

void MprisPlayerAdaptor::Pause() {
  if (m_player)
    emit m_player->pauseRequested();
}

void MprisPlayerAdaptor::PlayPause() {
  if (m_player)
    emit m_player->playPauseRequested();
}

void MprisPlayerAdaptor::Stop() {
  if (m_player)
    emit m_player->stopRequested();
}
#endif // Q_OS_LINUX
