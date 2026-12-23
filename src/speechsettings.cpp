#include "speechsettings.h"
#include "transcriber.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QStorageInfo>
#include <QVBoxLayout>

SpeechSettings::SpeechSettings(QWidget *parent) : QGroupBox(parent) {
  setObjectName(QStringLiteral("speechSettings"));
  setTitle(tr("Voice notes to text"));
  auto *top = new QVBoxLayout(this);
  m_enabled = new QCheckBox(tr("Transcribe voice notes on this computer"));
  m_enabled->setObjectName(QStringLiteral("speechEnabled"));
  top->addWidget(m_enabled);
  auto *hint = new QLabel(
      tr("Adds a button to each voice note. The audio never leaves this computer, "
         "and the other person is not told that you heard it. Only the model is "
         "downloaded, once, from huggingface.co. The text can contain mistakes."));
  hint->setWordWrap(true);
  top->addWidget(hint);

  auto *label = new QLabel(tr("Model"));
  m_model = new QComboBox;
  m_model->setObjectName(QStringLiteral("speechModel"));
  label->setBuddy(m_model);
  const auto models = Speech::models();
  for (const Speech::Model &m : models)
    m_model->addItem(m.name, m.id);
  const QString current = Speech::currentModel();
  m_model->setCurrentIndex(current.isEmpty() ? 1 : m_model->findData(current));
  m_download = new QPushButton(tr("Download"));
  m_download->setObjectName(QStringLiteral("speechDownload"));
  m_remove = new QPushButton(tr("Delete"));
  m_remove->setObjectName(QStringLiteral("speechRemove"));
  auto *row = new QHBoxLayout;
  row->addWidget(label);
  row->addWidget(m_model, 1);
  row->addWidget(m_download);
  row->addWidget(m_remove);
  top->addLayout(row);

  m_progress = new QProgressBar;
  m_cancel = new QPushButton(tr("Cancel"));
  row = new QHBoxLayout;
  row->addWidget(m_progress, 1);
  row->addWidget(m_cancel);
  top->addLayout(row);
  m_status = new QLabel;
  m_status->setWordWrap(true);
  top->addWidget(m_status);

  connect(m_enabled, &QCheckBox::toggled, this, [this](bool on) {
    Speech::setEnabled(on);
    emit changed();
  });
  connect(m_model, &QComboBox::currentIndexChanged, this, [this] {
    if (Speech::isInstalled(selected()))
      Speech::setCurrentModel(selected());
    m_status->clear();
    refresh();
  });
  connect(m_download, &QPushButton::clicked, this, &SpeechSettings::download);
  connect(m_remove, &QPushButton::clicked, this, [this] {
    Speech::removeModel(selected());
    refresh();
    emit changed();
  });
  connect(m_cancel, &QPushButton::clicked, this, [this] {
    delete m_running;
    m_running = nullptr;
    refresh();
  });
  refresh();
}

QString SpeechSettings::selected() const {
  return m_model->currentData().toString();
}

void SpeechSettings::refresh() {
  const bool can = Speech::supported();
  const bool installed = Speech::isInstalled(selected());
  const QSignalBlocker block(m_enabled);
  m_enabled->setChecked(Speech::isEnabled());
  m_enabled->setEnabled(can && !Speech::currentModel().isEmpty());
  m_model->setEnabled(can && !m_running);
  m_download->setVisible(!installed);
  m_download->setEnabled(can && !m_running);
  m_remove->setVisible(installed);
  m_progress->setVisible(m_running);
  m_cancel->setVisible(m_running);
  if (!can)
    m_status->setText(tr("This processor or this build of Whatly cannot do it."));
  m_status->setVisible(!m_status->text().isEmpty());
}

void SpeechSettings::download() {
  const QString id = selected();
  const auto models = Speech::models();
  const PublishedFile file = models.at(m_model->currentIndex()).file;
  const QString path = Speech::modelPath(id);
  QDir().mkpath(QFileInfo(path).path());
  // A full disk damages more than this download.
  if (QStorageInfo(QFileInfo(path).path()).bytesAvailable() < file.size + 200000000) {
    m_status->setText(tr("There is not enough free space on the disk."));
    refresh();
    return;
  }
  m_status->clear();
  m_progress->setValue(0);
  m_running = new CheckedDownload(file, path, this);
  connect(m_running, &CheckedDownload::progress, m_progress, &QProgressBar::setValue);
  const auto finished = [this] {
    m_running->deleteLater();
    m_running = nullptr;
    refresh();
  };
  connect(m_running, &CheckedDownload::failed, this, [this, finished](bool damaged) {
    m_status->setText(damaged
                          ? tr("The downloaded file is damaged. Try again.")
                          : tr("The model could not be downloaded. Try again."));
    finished();
  });
  connect(m_running, &CheckedDownload::ready, this, [this, finished, id] {
    Speech::setCurrentModel(id);
    Speech::setEnabled(true); // what it was downloaded for
    finished();
    emit changed();
  });
  refresh();
  m_running->start();
}
