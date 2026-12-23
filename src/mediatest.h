#ifndef MEDIATEST_H
#define MEDIATEST_H

#include <QDialog>

class QWebEnginePage;

// Settings → "Test camera, microphone and screen". Uses the same engine that
// WhatsApp's calls use, so what works here is what will work in a call, but on a
// page and a profile of its own: nothing is recorded, sent or remembered.
class MediaTestDialog : public QDialog {
  Q_OBJECT
public:
  explicit MediaTestDialog(QWidget *parent = nullptr);
  QWebEnginePage *page() const { return m_page; }

private:
  static QString html();
  QWebEnginePage *m_page = nullptr;
};

#endif // MEDIATEST_H
