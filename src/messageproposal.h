#ifndef MESSAGEPROPOSAL_H
#define MESSAGEPROPOSAL_H

#include <QDialog>

class QPushButton;

// Asks the user whether a message an AI client wrote may be sent. Shows exactly
// what would go out, as plain text, and to whom. It is built not to be approved
// by accident: it does not take the keyboard, Enter means no, the Send button
// wakes up after a moment, and no answer in time means no.
class MessageProposalDialog : public QDialog {
  Q_OBJECT
public:
  static constexpr int kAnswerSeconds = 45;

  MessageProposalDialog(const QString &account, const QString &chat,
                        const QString &text, QWidget *parent = nullptr);
  bool timedOut() const { return m_left <= 0; }

private:
  void tick();

  QPushButton *m_send = nullptr;
  QPushButton *m_refuse = nullptr;
  int m_left = kAnswerSeconds;
};

#endif // MESSAGEPROPOSAL_H
