#include "transcriber.h"
#include "portable.h"
#include "settingsmanager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QThread>
#include <QtEndian>

#include <utility>
#include <vector>

#ifdef WHATLY_TRANSCRIBE
#include "whisper.h"
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
const char kEnabledKey[] = "transcription/enabled";
const char kModelKey[] = "transcription/model";

QSettings &settings() { return SettingsManager::instance().settings(); }
} // namespace

QList<Speech::Model> Speech::models() {
  // One fixed revision, so that the hashes cannot go stale.
  const auto file = [](const char *name, const char *sha256, qint64 size) {
    return PublishedFile{
        QUrl(QStringLiteral("https://huggingface.co/ggerganov/whisper.cpp/resolve/"
                            "5359861c739e955e79d9a303bcbc70fb988958b1/") +
             QLatin1String(name)),
        sha256, size};
  };
  return {
      {QStringLiteral("base"),
       QCoreApplication::translate("Speech", "Fast (60 MB)"),
       file("ggml-base-q5_1.bin",
            "422f1ae452ade6f30a004d7e5c6a43195e4433bc370bf23fac9cc591f01a8898",
            59707625)},
      {QStringLiteral("small"),
       QCoreApplication::translate("Speech", "Balanced (190 MB)"),
       file("ggml-small-q5_1.bin",
            "ae85e4a935d7a567bd102fe55afc16bb595bdb618e11b2fc7591bc08120411bb",
            190085487)},
      {QStringLiteral("large-v3-turbo"),
       QCoreApplication::translate("Speech", "Most accurate, slow (575 MB)"),
       file("ggml-large-v3-turbo-q5_0.bin",
            "394221709cd5ad1f40c46e6031ca61bce88931e6e088c188294c6d5a55ffa7e2",
            574041195)},
  };
}

bool Speech::supported() {
#ifndef WHATLY_TRANSCRIBE
  return false;
#elif defined(Q_PROCESSOR_X86) && defined(Q_OS_WIN)
  return IsProcessorFeaturePresent(40); // PF_AVX2_INSTRUCTIONS_AVAILABLE
#elif defined(Q_PROCESSOR_X86)
  return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#else
  return true;
#endif
}

QString Speech::modelPath(const QString &id) {
  return Portable::location(QStandardPaths::AppLocalDataLocation) +
         QStringLiteral("/speech/%1.bin").arg(id);
}

bool Speech::isInstalled(const QString &id) {
  const QList<Model> all = models();
  for (const Model &m : all)
    if (m.id == id)
      return QFileInfo(modelPath(id)).size() == m.file.size;
  return false;
}

void Speech::removeModel(const QString &id) { QFile::remove(modelPath(id)); }

QString Speech::currentModel() {
  const QString chosen = settings().value(QLatin1String(kModelKey)).toString();
  if (isInstalled(chosen))
    return chosen;
  const QList<Model> all = models();
  for (const Model &m : all)
    if (isInstalled(m.id))
      return m.id;
  return QString();
}

void Speech::setCurrentModel(const QString &id) {
  settings().setValue(QLatin1String(kModelKey), id);
}

bool Speech::isEnabled() {
  return supported() && settings().value(QLatin1String(kEnabledKey), false).toBool() &&
         !currentModel().isEmpty();
}

void Speech::setEnabled(bool on) {
  settings().setValue(QLatin1String(kEnabledKey), on);
}

Speech::Result Speech::transcribe(const QString &modelFile, const QByteArray &pcm,
                                  const std::atomic<bool> &stop,
                                  const std::function<void(int)> &progress) {
  Result result;
#ifdef WHATLY_TRANSCRIBE
  if (!supported())
    return result;
  // It writes a page of details for every file.
  whisper_log_set([](ggml_log_level, const char *, void *) {}, nullptr);
  whisper_context_params loading = whisper_context_default_params();
  loading.use_gpu = false;
  whisper_context *context = whisper_init_from_file_with_params(
      QDir::toNativeSeparators(modelFile).toUtf8().constData(), loading);
  if (!context)
    return result;

  std::vector<float> samples(size_t(pcm.size() / 2));
  for (size_t i = 0; i < samples.size(); ++i)
    samples[i] = qFromLittleEndian<qint16>(pcm.constData() + i * 2) / 32768.0f;
  // It does not take less than a second.
  samples.resize(qMax(samples.size(), size_t(kSampleRate) * 11 / 10), 0.0f);

  whisper_full_params params =
      whisper_full_default_params(WHISPER_SAMPLING_BEAM_SEARCH);
  params.language = "auto";
  params.n_threads = qBound(1, QThread::idealThreadCount() - 1, 8);
  params.suppress_nst = true; // no "[music]" and the like
  params.print_progress = params.print_realtime = params.print_timestamps = false;
  params.abort_callback = [](void *s) {
    return static_cast<const std::atomic<bool> *>(s)->load();
  };
  params.abort_callback_user_data = const_cast<std::atomic<bool> *>(&stop);
  params.progress_callback = [](whisper_context *, whisper_state *, int percent,
                                void *f) {
    if (const auto &report = *static_cast<const std::function<void(int)> *>(f))
      report(percent);
  };
  params.progress_callback_user_data = const_cast<std::function<void(int)> *>(&progress);

  if (whisper_full(context, params, samples.data(), int(samples.size())) == 0 &&
      !stop) {
    result.ok = true;
    QByteArray text; // a character can be split between two segments
    for (int i = 0; i < whisper_full_n_segments(context); ++i)
      // Over silence it makes up a sentence.
      if (whisper_full_get_segment_no_speech_prob(context, i) < 0.6f)
        text += whisper_full_get_segment_text(context, i);
    result.text = QString::fromUtf8(text).simplified();
  }
  whisper_free(context);
#else
  Q_UNUSED(modelFile)
  Q_UNUSED(pcm)
  Q_UNUSED(stop)
  Q_UNUSED(progress)
#endif
  return result;
}

Transcriber::Transcriber(QObject *parent) : QObject(parent) {}

Transcriber::~Transcriber() {
  stop();
  if (m_thread)
    m_thread->wait();
  delete m_thread;
}

void Transcriber::stop() { m_stop = true; }

void Transcriber::start(const QByteArray &pcm) {
  if (m_thread)
    return;
  m_stop = false;
  const QString model = Speech::modelPath(Speech::currentModel());
  m_thread = QThread::create([this, model, pcm] {
    const Speech::Result r = Speech::transcribe(
        model, pcm, m_stop, [this](int percent) { emit progress(percent); });
    QMetaObject::invokeMethod(
        this,
        [this, r] {
          m_thread->wait();
          delete std::exchange(m_thread, nullptr);
          emit finished(r.ok, r.text);
        },
        Qt::QueuedConnection);
  });
  m_thread->start(QThread::LowPriority);
}
