#include "unreadinbox.h"
#include "chatnav.h"

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWebEnginePage>

#include <algorithm>
#include <utility>

namespace {
enum Role { AccountRole = Qt::UserRole, NameRole, IdRole };
} // namespace

QString UnreadInboxDialog::script() {
  return QStringLiteral(R"JS(
(function () {
  try {
    var out = window.require('WAWebChatCollection').ChatCollection.getModelsArray()
      .filter(function (c) {
        return ['c.us', 'lid', 'g.us'].indexOf(c.id.server) >= 0 &&
               (c.unreadCount || c.markedUnread) && !c.archive && !c.isLocked &&
               c.formattedTitle;
      }).map(function (c) {
        // -1 is "marked as unread by hand".
        return { id: c.id._serialized, name: c.formattedTitle,
                 count: Math.max(c.unreadCount || 0, 0), t: c.t || 0,
                 muted: !!(c.muteExpiration || (c.mute && c.mute.expiration)) };
      });
    out.sort(function (a, b) { return b.t - a.t; });
    return JSON.stringify(out);
  } catch (e) { return ''; }
})();
)JS");
}

UnreadInboxDialog::UnreadInboxDialog(std::function<QList<Source>()> sources,
                                     QWidget *parent)
    : QDialog(parent), m_sources(std::move(sources)), m_timer(new QTimer(this)) {
  setWindowTitle(tr("Unread in all accounts"));
  resize(560, 480);
  auto *top = new QVBoxLayout(this);

  m_search = new QLineEdit;
  m_search->setPlaceholderText(tr("Search by name…"));
  m_search->setAccessibleName(tr("Search by name…"));
  m_search->setClearButtonEnabled(true);
  m_account = new QComboBox;
  m_account->setAccessibleName(tr("Account"));
  m_account->addItem(tr("All accounts"));
  auto *row = new QHBoxLayout;
  row->addWidget(m_search, 1);
  row->addWidget(m_account);
  top->addLayout(row);

  m_list = new QTreeWidget;
  m_list->setAccessibleName(windowTitle());
  m_list->setRootIsDecorated(false);
  m_list->setHeaderLabels(
      {tr("Chat"), tr("Account"), tr("Unread"), tr("Last message")});
  m_list->header()->setStretchLastSection(false);
  m_list->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  top->addWidget(m_list, 1);
  m_status = new QLabel;
  m_status->setWordWrap(true);
  top->addWidget(m_status);

  m_open = new QPushButton(tr("Open chat"));
  m_open->setObjectName(QStringLiteral("open"));
  m_open->setDefault(true);
  m_read = new QPushButton(tr("Mark as read"));
  m_read->setObjectName(QStringLiteral("read"));
  m_remind = new QPushButton(tr("Remind me tomorrow"));
  m_remind->setObjectName(QStringLiteral("remind"));
  auto *close = new QPushButton(tr("Close"));
  row = new QHBoxLayout;
  row->addWidget(m_read);
  row->addWidget(m_remind);
  row->addStretch();
  row->addWidget(m_open);
  row->addWidget(close);
  top->addLayout(row);

  const auto open = [this] {
    if (const QTreeWidgetItem *i = m_list->currentItem())
      emit openChat(i->data(0, AccountRole).toString(),
                    i->data(0, NameRole).toString(),
                    i->data(0, IdRole).toString());
  };
  connect(m_open, &QPushButton::clicked, this, open);
  connect(m_list, &QTreeWidget::itemDoubleClicked, this, open);
  connect(m_read, &QPushButton::clicked, this, &UnreadInboxDialog::markRead);
  connect(m_remind, &QPushButton::clicked, this, [this] {
    if (const QTreeWidgetItem *i = m_list->currentItem())
      emit remind(i->data(0, AccountRole).toString(),
                  i->data(0, NameRole).toString());
  });
  connect(close, &QPushButton::clicked, this, &QDialog::reject);
  connect(m_search, &QLineEdit::textChanged, this, &UnreadInboxDialog::rebuild);
  connect(m_account, &QComboBox::currentIndexChanged, this,
          &UnreadInboxDialog::rebuild);
  connect(m_list, &QTreeWidget::currentItemChanged, this,
          [this](const QTreeWidgetItem *i) {
            m_open->setEnabled(i);
            m_remind->setEnabled(i);
            m_read->setEnabled(i && !i->data(0, IdRole).toString().isEmpty());
          });

  // While the app is locked this window is hidden, and has nothing to ask.
  connect(m_timer, &QTimer::timeout, this, [this] {
    if (isVisible())
      refresh();
  });
  m_timer->start(3000);
  refresh();
}

void UnreadInboxDialog::refresh() {
  const QList<Source> sources = m_sources();
  const QPointer<UnreadInboxDialog> self(this);
  for (const Source &s : sources)
    if (s.page)
      s.page->runJavaScript(script(), [self, id = s.id](const QVariant &v) {
        const QJsonDocument doc = QJsonDocument::fromJson(v.toString().toUtf8());
        if (!self || !doc.isArray())
          return; // still loading: keep what was known
        self->m_chats[id] = doc.array();
        self->rebuild();
      });
  rebuild();
}

void UnreadInboxDialog::rebuild() {
  const QList<Source> sources = m_sources();
  {
    const QSignalBlocker block(m_account);
    const QVariant chosen = m_account->currentData();
    m_account->clear();
    m_account->addItem(tr("All accounts"));
    for (const Source &s : sources)
      m_account->addItem(s.name, s.id);
    m_account->setCurrentIndex(qMax(0, chosen.isValid() ? m_account->findData(chosen) : 0));
    m_account->setVisible(sources.size() > 1);
  }
  m_list->setColumnHidden(1, sources.size() < 2);

  struct Row {
    QString account, accountName, name, id;
    int count;
    qint64 t;
    bool muted;
  };
  QList<Row> rows;
  int stale = 0;
  for (const Source &s : sources) {
    if (m_account->currentIndex() > 0 && m_account->currentData() != s.id)
      continue;
    if (s.page && m_chats.contains(s.id)) {
      const QJsonArray chats = m_chats.value(s.id);
      for (const QJsonValue &v : chats)
        rows << Row{s.id,
                    s.name,
                    v[QLatin1String("name")].toString(),
                    v[QLatin1String("id")].toString(),
                    v[QLatin1String("count")].toInt(),
                    v[QLatin1String("t")].toInteger(),
                    v[QLatin1String("muted")].toBool()};
    } else {
      ++stale;
      for (const auto &chat : s.known)
        rows << Row{s.id, s.name, chat.first, QString(), chat.second, 0, false};
    }
  }
  std::stable_sort(rows.begin(), rows.end(),
                   [](const Row &a, const Row &b) { return a.t > b.t; });

  // The list is redrawn under the user every few seconds: keep their place.
  const auto keyOf = [](const QTreeWidgetItem *i) {
    return i ? QStringList{i->data(0, AccountRole).toString(),
                           i->data(0, IdRole).toString(),
                           i->data(0, NameRole).toString()}
             : QStringList();
  };
  const QStringList current = keyOf(m_list->currentItem());
  QTreeWidgetItem *selected = nullptr;
  {
    const QSignalBlocker block(m_list);
    m_list->clear();
    for (const Row &r : std::as_const(rows)) {
      if (!r.name.contains(m_search->text().trimmed(), Qt::CaseInsensitive))
        continue;
      const QDateTime when = QDateTime::fromSecsSinceEpoch(r.t);
      const QLocale locale;
      auto *item = new QTreeWidgetItem(
          m_list,
          {r.muted ? tr("%1 (muted)").arg(r.name) : r.name, r.accountName,
           r.count ? locale.toString(r.count) : QStringLiteral("•"),
           !r.t ? QString()
           : when.date() == QDate::currentDate()
               ? locale.toString(when.time(), QLocale::ShortFormat)
               : locale.toString(when.date(), QLocale::ShortFormat)});
      item->setData(0, AccountRole, r.account);
      item->setData(0, NameRole, r.name);
      item->setData(0, IdRole, r.id);
      if (keyOf(item) == current)
        selected = item;
    }
  }
  m_list->setCurrentItem(selected ? selected : m_list->topLevelItem(0));
  const bool any = m_list->currentItem();
  m_open->setEnabled(any);
  m_remind->setEnabled(any);
  m_read->setEnabled(
      any && !m_list->currentItem()->data(0, IdRole).toString().isEmpty());

  const int shown = m_list->topLevelItemCount();
  QString text = shown ? tr("Unread chats: %1").arg(shown) : tr("Nothing unread.");
  if (stale)
    text += QLatin1Char('\n') +
            tr("Accounts not loaded show what they last reported: %1").arg(stale);
  m_status->setText(text);
}

void UnreadInboxDialog::markRead() {
  const QTreeWidgetItem *item = m_list->currentItem();
  if (!item)
    return;
  const QString account = item->data(0, AccountRole).toString();
  const QString name = item->data(0, NameRole).toString();
  const QString id = item->data(0, IdRole).toString();
  const QPointer<UnreadInboxDialog> self(this);
  const QList<Source> sources = m_sources();
  for (const Source &s : sources)
    if (s.id == account && s.page && !id.isEmpty())
      s.page->runJavaScript(ChatNav::markReadScript(name, id),
                            [self](const QVariant &) {
                              if (self)
                                self->refresh();
                            });
}
