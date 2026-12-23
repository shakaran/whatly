#include "messageproposal.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

MessageProposalDialog::MessageProposalDialog(const QString &account,
                                             const QString &chat,
                                             const QString &text,
                                             QWidget *parent)
    : QDialog(parent) {
  setWindowTitle(tr("Send this message?"));
  setAttribute(Qt::WA_ShowWithoutActivating);

  const auto plain = [this](const QString &s) {
    auto *l = new QLabel(s, this);
    l->setTextFormat(Qt::PlainText); // names come from outside
    l->setWordWrap(true);
    return l;
  };
  auto *layout = new QVBoxLayout(this);
  layout->addWidget(plain(
      tr("An AI client wants to send this message as you. Check the chat and "
         "the text before you accept.")));
  auto *to = plain(tr("To: %1").arg(chat));
  to->setObjectName(QStringLiteral("proposalChat"));
  QFont bold = to->font();
  bold.setBold(true);
  to->setFont(bold);
  layout->addWidget(to);
  if (!account.isEmpty())
    layout->addWidget(plain(tr("From account: %1").arg(account)));

  auto *body = new QPlainTextEdit(text, this);
  body->setObjectName(QStringLiteral("proposalText"));
  body->setReadOnly(true);
  body->setMinimumSize(380, 140);
  layout->addWidget(body);

  auto *buttons = new QDialogButtonBox(this);
  m_send = buttons->addButton(tr("Send"), QDialogButtonBox::AcceptRole);
  m_refuse = buttons->addButton(QString(), QDialogButtonBox::RejectRole);
  m_send->setObjectName(QStringLiteral("proposalSend"));
  m_send->setAutoDefault(false);
  m_send->setEnabled(false);
  m_refuse->setDefault(true);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

  QTimer::singleShot(1500, m_send, [this] { m_send->setEnabled(true); });
  auto *clock = new QTimer(this);
  connect(clock, &QTimer::timeout, this, &MessageProposalDialog::tick);
  clock->start(1000);
  m_refuse->setText(tr("Don't send (%1)").arg(m_left));
}

void MessageProposalDialog::tick() {
  if (--m_left <= 0)
    return reject();
  m_refuse->setText(tr("Don't send (%1)").arg(m_left));
}
