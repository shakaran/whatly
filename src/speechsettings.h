#ifndef SPEECHSETTINGS_H
#define SPEECHSETTINGS_H

#include <QGroupBox>

class CheckedDownload;
class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;

// The part of Settings about turning voice notes into text: whether, and with
// which model.
class SpeechSettings : public QGroupBox {
  Q_OBJECT
public:
  explicit SpeechSettings(QWidget *parent = nullptr);

signals:
  void changed();

private:
  void refresh();
  void download();
  QString selected() const;
  QCheckBox *m_enabled;
  QComboBox *m_model;
  QPushButton *m_download, *m_remove, *m_cancel;
  QProgressBar *m_progress;
  QLabel *m_status;
  CheckedDownload *m_running = nullptr;
};

#endif // SPEECHSETTINGS_H
