#ifndef TRANSCRIBER_H
#define TRANSCRIBER_H

#include "checkeddownload.h"

#include <QList>
#include <QObject>
#include <QString>

#include <atomic>
#include <functional>

// Speech to text on this computer, with whisper.cpp (src/whisper). The model is
// downloaded apart, once, and nothing else goes over the network.
namespace Speech {

struct Model {
  QString id;
  QString name; // translated, with its size
  PublishedFile file;
};
QList<Model> models(); // from the fastest to the most accurate

// Whether this build has it and this processor can run it.
bool supported();

QString modelPath(const QString &id);
bool isInstalled(const QString &id);
void removeModel(const QString &id);

// The model in use, empty if none is installed.
QString currentModel();
void setCurrentModel(const QString &id);
// On, and with a model to use.
bool isEnabled();
void setEnabled(bool on);

constexpr int kSampleRate = 16000;
constexpr int kMaxMinutes = 30;

struct Result {
  bool ok = false; // false: no model, not a model, or stopped
  QString text;    // empty when nobody speaks
};
// Blocks for as long as it takes. `pcm` is mono, 16 bits, kSampleRate.
Result transcribe(const QString &modelFile, const QByteArray &pcm,
                  const std::atomic<bool> &stop,
                  const std::function<void(int percent)> &progress = {});

} // namespace Speech

// Runs them in the background, one at a time.
class Transcriber : public QObject {
  Q_OBJECT
public:
  explicit Transcriber(QObject *parent = nullptr);
  ~Transcriber() override; // stops the one that is running
  void start(const QByteArray &pcm);
  void stop();

signals:
  void progress(int percent);
  void finished(bool ok, const QString &text);

private:
  class QThread *m_thread = nullptr;
  std::atomic<bool> m_stop{false};
};

#endif // TRANSCRIBER_H
