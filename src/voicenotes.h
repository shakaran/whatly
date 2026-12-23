#ifndef VOICENOTES_H
#define VOICENOTES_H

#include <QObject>
#include <QStringList>

class QWebEnginePage;
class Transcriber;

// A "Transcribe" button under each voice note of a page, and the text in its
// place. The text lives in the page only: it is not saved anywhere.
class VoiceNotes : public QObject {
  Q_OBJECT
public:
  explicit VoiceNotes(QWebEnginePage *page);

  // Printed by the page when the button is pressed; the message id follows.
  static constexpr QLatin1String kRequest{"WHATLY_TRANSCRIBE "};

  // Show or hide the buttons, as the settings say.
  void apply();
  void transcribe(const QString &messageId);

  static QString buttonsScript();
  static QString hideScript();
  // Fetches the audio and leaves it as base64 of 16-bit samples, "!" if there is
  // no file or "?" if it is too long. Playing it is not involved, so the other
  // person is not told that it was heard.
  static QString audioScript(const QString &messageId);
  static QString takeAudioScript();
  // `kind`: "busy", "text" or "failed".
  static QString showScript(const QString &messageId, const QString &kind,
                            const QString &text);

private:
  void next();
  void show(const QString &kind, const QString &text);
  void done(const QString &kind, const QString &text);
  QWebEnginePage *m_page;
  Transcriber *m_transcriber;
  QStringList m_waiting;
  QString m_current;
};

#endif // VOICENOTES_H
