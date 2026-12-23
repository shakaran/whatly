#include "awaitingreply.h"
#include "settingsmanager.h"

#include <QCheckBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWebEnginePage>

QString AwaitingReplyDialog::script() {
  return QStringLiteral(R"JS(
(function () {
  window.__whatlyAwaiting = null;
  var SKIP = ['e2e_notification', 'notification_template', 'notification', 'gp2',
              'protocol', 'broadcast_notification', 'ciphertext', 'debug', 'revoked'];
  function last(c) {
    var ms = c.msgs.getModelsArray().filter(function (m) {
      return SKIP.indexOf(m.type) < 0;
    });
    return ms.reduce(function (a, m) { return !a || m.t >= a.t ? m : a; }, null);
  }
  (async function () {
    var me = [];
    try {
      var u = window.require('WAWebUserPrefsMeUser');
      [u.getMaybeMePnUser(), u.getMaybeMeLidUser()].forEach(function (x) {
        if (x) me.push(x._serialized);
      });
    } catch (e) {}
    var chats = window.require('WAWebChatCollection').ChatCollection.getModelsArray()
      .filter(function (c) {
        return ['c.us', 'lid', 'g.us'].indexOf(c.id.server) >= 0 && !c.archive &&
               !c.isLocked && c.formattedTitle && me.indexOf(c.id._serialized) < 0;
      });
    var out = [];
    for (var i = 0; i < chats.length; i++) {
      var c = chats[i], m = last(c);
      // Only a notice at the end, such as a changed number: look a little further.
      for (var n = 0; !m && n < 2; n++) {
        await window.require('WAWebChatLoadMessages').loadEarlierMsgs({ chat: c });
        m = last(c);
      }
      if (m && m.id.fromMe)
        out.push({ id: c.id._serialized, name: c.formattedTitle, t: m.t,
                   group: c.id.server === 'g.us' });
    }
    out.sort(function (a, b) { return a.t - b.t; });
    window.__whatlyAwaiting = JSON.stringify(out);
  })().catch(function () { window.__whatlyAwaiting = '{"error":true}'; });
})();
)JS");
}

AwaitingReplyDialog::AwaitingReplyDialog(QWebEnginePage *page, QWidget *parent)
    : QDialog(parent), m_page(page) {
  setWindowTitle(tr("Waiting for a reply"));
  resize(480, 460);
  QSettings &s = SettingsManager::instance().settings();
  auto *top = new QVBoxLayout(this);

  auto *label = new QLabel(tr("Days without an answer:"));
  m_days = new QSpinBox;
  m_days->setRange(1, 365);
  m_days->setValue(s.value(QStringLiteral("awaiting/days"), 3).toInt());
  label->setBuddy(m_days);
  m_groups = new QCheckBox(tr("Include groups"));
  m_groups->setChecked(s.value(QStringLiteral("awaiting/groups"), false).toBool());
  auto *row = new QHBoxLayout;
  row->addWidget(label);
  row->addWidget(m_days);
  row->addStretch();
  row->addWidget(m_groups);
  top->addLayout(row);

  m_list = new QTreeWidget;
  m_list->setRootIsDecorated(false);
  m_list->setHeaderLabels({tr("Chat"), tr("Your last message")});
  m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  m_list->header()->setStretchLastSection(false);
  m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  top->addWidget(m_list, 1);
  m_status = new QLabel(tr("Reading your chats…"));
  m_status->setWordWrap(true);
  top->addWidget(m_status);

  m_open = new QPushButton(tr("Open chat"));
  m_open->setObjectName(QStringLiteral("open"));
  m_remind = new QPushButton(tr("Remind me tomorrow"));
  m_remind->setObjectName(QStringLiteral("remind"));
  auto *close = new QPushButton(tr("Close"));
  row = new QHBoxLayout;
  row->addWidget(m_remind);
  row->addStretch();
  row->addWidget(m_open);
  row->addWidget(close);
  top->addLayout(row);
  m_open->setDefault(true);

  const auto current = [this] {
    return m_list->currentItem() ? m_list->currentItem()->text(0) : QString();
  };
  const auto buttons = [this] {
    m_open->setEnabled(m_list->currentItem());
    m_remind->setEnabled(m_list->currentItem());
  };
  buttons();
  connect(m_list, &QTreeWidget::currentItemChanged, this, buttons);
  const auto open = [this, current] {
    if (!current().isEmpty())
      emit openChat(current());
  };
  connect(m_open, &QPushButton::clicked, this, open);
  connect(m_list, &QTreeWidget::itemDoubleClicked, this, open);
  connect(m_remind, &QPushButton::clicked, this,
          [this, current] { emit remind(current()); });
  connect(close, &QPushButton::clicked, this, &QDialog::reject);
  connect(m_days, &QSpinBox::valueChanged, this, [this](int days) {
    SettingsManager::instance().settings().setValue(
        QStringLiteral("awaiting/days"), days);
    refresh();
  });
  connect(m_groups, &QCheckBox::toggled, this, [this](bool on) {
    SettingsManager::instance().settings().setValue(
        QStringLiteral("awaiting/groups"), on);
    refresh();
  });

  m_days->setEnabled(false);
  m_groups->setEnabled(false);
  page->runJavaScript(script());
  poll(0);
}

void AwaitingReplyDialog::poll(int tries) {
  QTimer::singleShot(250, this, [this, tries] {
    if (!m_page)
      return reject();
    const QPointer<AwaitingReplyDialog> self(this);
    m_page->runJavaScript(
        QStringLiteral("window.__whatlyAwaiting || ''"),
        [self, tries](const QVariant &v) {
          if (!self)
            return;
          if (v.toString().isEmpty() && tries < 120)
            return self->poll(tries + 1);
          const QJsonDocument doc = QJsonDocument::fromJson(v.toString().toUtf8());
          if (!doc.isArray()) {
            self->m_status->setText(
                tr("WhatsApp did not give the list of chats. Wait until it has "
                   "loaded."));
            return;
          }
          self->m_chats = doc.array();
          self->m_days->setEnabled(true);
          self->m_groups->setEnabled(true);
          self->refresh();
        });
  });
}

void AwaitingReplyDialog::refresh() {
  m_list->clear();
  const qint64 before =
      QDateTime::currentDateTime().addDays(-m_days->value()).toSecsSinceEpoch();
  for (const QJsonValue &v : m_chats) {
    const qint64 t = v[QLatin1String("t")].toInteger();
    if (t > before || (v[QLatin1String("group")].toBool() && !m_groups->isChecked()))
      continue;
    new QTreeWidgetItem(
        m_list, {v[QLatin1String("name")].toString(),
                 QLocale().toString(QDateTime::fromSecsSinceEpoch(t).date(),
                                    QLocale::ShortFormat)});
  }
  m_status->setText(m_list->topLevelItemCount()
                        ? tr("Chats waiting: %1").arg(m_list->topLevelItemCount())
                        : tr("Nobody owes you a reply."));
}
