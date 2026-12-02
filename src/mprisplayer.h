#ifndef MPRISPLAYER_H
#define MPRISPLAYER_H

#include <QObject>
#include <QString>
#include <QStringList>

#if defined(Q_OS_LINUX)
#include <QDBusAbstractAdaptor>
#endif

// Exposes an MPRIS2 D-Bus media player on Linux (org.mpris.MediaPlayer2.whatly)
// so desktop media keys (Play/Pause/Stop) and KDE/GNOME media applets control
// WhatsApp Web voice notes and videos. Pure JS builders are available on all
// platforms and unit-tested.
class MprisPlayer : public QObject {
  Q_OBJECT
public:
  explicit MprisPlayer(QObject *parent = nullptr);
  ~MprisPlayer() override;

  // Register org.mpris.MediaPlayer2.whatly (or .instance<pid> if taken) on
  // the session bus. Returns false on non-Linux or if the bus is unavailable.
  bool tryRegister();

  static QString playPauseScript();
  static QString pauseAllScript();
  static QString playLastScript();

signals:
  void playPauseRequested();
  void playRequested();
  void pauseRequested();
  void stopRequested();
  void raiseRequested();

private:
  bool m_registered = false;
  QString m_serviceName;
};

#if defined(Q_OS_LINUX)
class MprisRootAdaptor : public QDBusAbstractAdaptor {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
  Q_PROPERTY(bool CanQuit READ canQuit CONSTANT)
  Q_PROPERTY(bool CanRaise READ canRaise CONSTANT)
  Q_PROPERTY(bool HasTrackList READ hasTrackList CONSTANT)
  Q_PROPERTY(QString Identity READ identity CONSTANT)
  Q_PROPERTY(QString DesktopEntry READ desktopEntry CONSTANT)
  Q_PROPERTY(QStringList SupportedUriSchemes READ supportedUriSchemes CONSTANT)
  Q_PROPERTY(QStringList SupportedMimeTypes READ supportedMimeTypes CONSTANT)
public:
  explicit MprisRootAdaptor(MprisPlayer *player);

  bool canQuit() const { return false; }
  bool canRaise() const { return true; }
  bool hasTrackList() const { return false; }
  QString identity() const;
  QString desktopEntry() const;
  QStringList supportedUriSchemes() const { return {}; }
  QStringList supportedMimeTypes() const { return {}; }

public slots:
  void Raise();
  void Quit() {}

private:
  MprisPlayer *m_player = nullptr;
};

class MprisPlayerAdaptor : public QDBusAbstractAdaptor {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
  Q_PROPERTY(QString PlaybackStatus READ playbackStatus CONSTANT)
  Q_PROPERTY(bool CanControl READ canControl CONSTANT)
  Q_PROPERTY(bool CanPlay READ canPlay CONSTANT)
  Q_PROPERTY(bool CanPause READ canPause CONSTANT)
  Q_PROPERTY(bool CanGoNext READ canGoNext CONSTANT)
  Q_PROPERTY(bool CanGoPrevious READ canGoPrevious CONSTANT)
  Q_PROPERTY(bool CanSeek READ canSeek CONSTANT)
public:
  explicit MprisPlayerAdaptor(MprisPlayer *player);

  QString playbackStatus() const { return QStringLiteral("Paused"); }
  bool canControl() const { return true; }
  bool canPlay() const { return true; }
  bool canPause() const { return true; }
  bool canGoNext() const { return false; }
  bool canGoPrevious() const { return false; }
  bool canSeek() const { return false; }

public slots:
  void Play();
  void Pause();
  void PlayPause();
  void Stop();

private:
  MprisPlayer *m_player = nullptr;
};
#endif // Q_OS_LINUX

#endif // MPRISPLAYER_H
