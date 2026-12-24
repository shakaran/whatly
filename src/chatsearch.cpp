#include "chatsearch.h"
#include "bulkexport.h"
#include "settingsmanager.h"

#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {
constexpr int kShown = 500;

QJsonDocument read(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll())
                                     : QJsonDocument();
}

QStringList wordsOf(const QString &query) {
  const QString q = query.trimmed();
  if (q.size() > 2 && q.startsWith(QLatin1Char('"')) && q.endsWith(QLatin1Char('"')))
    return {ChatSearch::fold(q.mid(1, q.size() - 2))};
  return ChatSearch::fold(q).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

QString when(const ChatExport::Message &m) {
  return m.t > 0 ? QLocale().toString(QDateTime::fromSecsSinceEpoch(m.t),
                                      QLocale::ShortFormat)
                 : m.ts;
}

QString who(const ChatExport::Message &m) {
  return m.direction == QLatin1String("out") ? ChatSearchDialog::tr("You") : m.sender;
}

QString what(const ChatExport::Message &m) {
  return m.text.isEmpty() ? QStringLiteral("[%1]").arg(m.type) : m.text;
}
} // namespace

QString ChatSearch::fold(const QString &text) {
  const QString apart = text.normalized(QString::NormalizationForm_KD);
  QString out;
  out.reserve(apart.size());
  for (const QChar c : apart)
    if (c.category() != QChar::Mark_NonSpacing)
      out += c.isSpace() ? QLatin1Char(' ') : c;
  return out.toCaseFolded();
}

QList<ChatSearch::Chat> ChatSearch::load(const QString &dir,
                                         const std::atomic<bool> &stop) {
  QList<Chat> out;
  const QFileInfoList folders =
      QDir(dir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
  for (const QFileInfo &f : folders) {
    if (stop)
      return {};
    const QJsonDocument doc = read(f.filePath() + QStringLiteral("/chat.json"));
    if (!doc.isArray())
      continue;
    Chat c;
    c.name = f.fileName();
    c.folder = f.filePath();
    c.id = read(f.filePath() + QStringLiteral("/whatly-export.json"))
               .object().value(QStringLiteral("chat")).toString();
    c.messages = ChatExport::parseJson(doc.array());
    for (const ChatExport::Message &m : std::as_const(c.messages))
      c.folded << fold(m.text + QLatin1Char(' ') + m.sender);
    out << c;
  }
  return out;
}

QList<ChatSearch::Hit> ChatSearch::find(const QList<Chat> &chats, const QString &query,
                                        int chat, qint64 since) {
  QList<Hit> out;
  const QStringList words = wordsOf(query);
  if (words.isEmpty())
    return out;
  for (int c = 0; c < chats.size(); ++c) {
    if (chat >= 0 && c != chat)
      continue;
    const Chat &in = chats.at(c);
    for (int i = 0; i < in.messages.size(); ++i) {
      if (in.messages.at(i).t < since)
        continue;
      const QString &text = in.folded.at(i);
      if (std::all_of(words.begin(), words.end(),
                      [&](const QString &w) { return text.contains(w); }))
        out << Hit{c, i};
    }
  }
  std::stable_sort(out.begin(), out.end(), [&](const Hit &a, const Hit &b) {
    return chats.at(a.chat).messages.at(a.message).t >
           chats.at(b.chat).messages.at(b.message).t;
  });
  return out;
}

QString ChatSearch::excerpt(const QString &text, const QString &query) {
  const QString line = text.simplified();
  const QStringList words = wordsOf(query);
  qsizetype at = words.isEmpty() ? 0 : fold(line).indexOf(words.first());
  // Taking the accents off can move it a little, which does not matter here.
  if (at < 60)
    return line.left(300);
  at = qMin(at, line.size() - 1) - 30;
  if (line.at(at).isLowSurrogate())
    --at;
  return QStringLiteral("…") + line.mid(at, 300);
}

ChatSearchDialog::ChatSearchDialog(QWidget *parent)
    : QDialog(parent), m_dir(BulkExporter::folder()),
      m_chats(std::make_shared<QList<ChatSearch::Chat>>()), m_wait(new QTimer(this)) {
  setWindowTitle(tr("Search exported chats"));
  resize(760, 600);
  auto *top = new QVBoxLayout(this);
  m_query = new QLineEdit;
  m_query->setObjectName(QStringLiteral("searchQuery"));
  m_query->setPlaceholderText(tr("Search in all chats"));
  m_query->setClearButtonEnabled(true);
  m_chat = new QComboBox;
  m_chat->setObjectName(QStringLiteral("searchChat"));
  m_chat->setAccessibleName(tr("Chat"));
  m_chat->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_chat->setMinimumContentsLength(16);
  m_date = new QComboBox;
  m_date->setAccessibleName(tr("Date"));
  m_date->addItem(tr("Any date"), 0);
  m_date->addItem(tr("Last 7 days"), 7);
  m_date->addItem(tr("Last 30 days"), 30);
  m_date->addItem(tr("Last 12 months"), 365);
  auto *row = new QHBoxLayout;
  row->addWidget(m_query, 1);
  row->addWidget(m_chat);
  row->addWidget(m_date);
  top->addLayout(row);

  m_list = new QTreeWidget;
  m_list->setObjectName(QStringLiteral("searchResults"));
  m_list->setAccessibleName(tr("Results"));
  m_list->setRootIsDecorated(false);
  m_list->setUniformRowHeights(true);
  m_list->setHeaderLabels({tr("Date"), tr("Chat"), tr("From"), tr("Message")});
  m_list->header()->resizeSection(0, 130);
  m_list->header()->resizeSection(1, 130);
  m_context = new QPlainTextEdit;
  m_context->setObjectName(QStringLiteral("searchContext"));
  m_context->setAccessibleName(tr("The message and those around it"));
  m_context->setReadOnly(true);
  auto *split = new QSplitter(Qt::Vertical);
  split->addWidget(m_list);
  split->addWidget(m_context);
  split->setStretchFactor(0, 3);
  split->setStretchFactor(1, 2);
  top->addWidget(split, 1);

  m_status = new QLabel;
  m_status->setObjectName(QStringLiteral("searchStatus"));
  m_status->setWordWrap(true);
  top->addWidget(m_status);
  m_open = new QPushButton(tr("Open chat"));
  m_folder = new QPushButton(tr("Open folder"));
  auto *change = new QPushButton(tr("Search in another folder…"));
  auto *close = new QPushButton(tr("Close"));
  row = new QHBoxLayout;
  row->addWidget(change);
  row->addStretch();
  row->addWidget(m_folder);
  row->addWidget(m_open);
  row->addWidget(close);
  top->addLayout(row);
  const auto buttons = {m_open, m_folder, change, close};
  for (QPushButton *b : buttons)
    b->setAutoDefault(false); // Enter in the search box is not a click

  m_wait->setSingleShot(true);
  m_wait->setInterval(200);
  connect(m_wait, &QTimer::timeout, this, &ChatSearchDialog::search);
  connect(m_query, &QLineEdit::textChanged, m_wait, qOverload<>(&QTimer::start));
  connect(m_chat, &QComboBox::currentIndexChanged, m_wait, qOverload<>(&QTimer::start));
  connect(m_date, &QComboBox::currentIndexChanged, m_wait, qOverload<>(&QTimer::start));
  connect(m_list, &QTreeWidget::currentItemChanged, this,
          &ChatSearchDialog::showContext);
  const auto selected = [this]() -> const ChatSearch::Chat * {
    const QTreeWidgetItem *item = m_list->currentItem();
    return item ? &m_chats->at(item->data(0, Qt::UserRole).toInt()) : nullptr;
  };
  const auto open = [this, selected] {
    if (const auto *c = selected())
      emit openChat(c->name, c->id);
  };
  connect(m_open, &QPushButton::clicked, this, open);
  connect(m_list, &QTreeWidget::itemActivated, this, open);
  connect(m_folder, &QPushButton::clicked, this, [selected] {
    if (const auto *c = selected())
      QDesktopServices::openUrl(QUrl::fromLocalFile(c->folder));
  });
  connect(change, &QPushButton::clicked, this, [this] {
    const QString dir = QFileDialog::getExistingDirectory(
        this, tr("Choose the folder with the exported chats"), m_dir);
    if (dir.isEmpty())
      return;
    m_dir = dir;
    load();
  });
  connect(close, &QPushButton::clicked, this, &QDialog::close);
  load();
}

ChatSearchDialog::~ChatSearchDialog() {
  m_stop = true;
  if (m_loader)
    m_loader->wait();
  delete m_loader;
}

void ChatSearchDialog::load() {
  if (m_loader)
    return;
  m_list->clear();
  m_status->setText(tr("Reading the exported chats…"));
  setCursor(Qt::BusyCursor);
  const auto chats = std::make_shared<QList<ChatSearch::Chat>>();
  m_loader = QThread::create([this, chats, dir = m_dir] {
    *chats = ChatSearch::load(dir, m_stop);
  });
  connect(m_loader, &QThread::finished, this, [this, chats] {
    m_loader->deleteLater();
    m_loader = nullptr;
    unsetCursor();
    m_chats = chats;
    const QSignalBlocker quiet(m_chat);
    m_chat->clear();
    m_chat->addItem(tr("All chats"), -1);
    for (int i = 0; i < m_chats->size(); ++i)
      m_chat->addItem(m_chats->at(i).name, i);
    search();
  });
  m_loader->start();
}

void ChatSearchDialog::search() {
  if (m_loader)
    return; // it searches when it ends
  m_list->clear();
  m_open->setEnabled(false);
  m_folder->setEnabled(false);
  if (m_chats->isEmpty()) {
    m_status->setText(tr("There are no exported chats in %1. Use \"Export several "
                         "chats\" first.").arg(QDir::toNativeSeparators(m_dir)));
    return;
  }
  const int days = m_date->currentData().toInt();
  const auto hits = ChatSearch::find(
      *m_chats, m_query->text(), m_chat->currentData().toInt(),
      days ? QDateTime::currentSecsSinceEpoch() - days * 86400LL : 0);
  QList<QTreeWidgetItem *> items;
  for (const ChatSearch::Hit &h : hits.first(qMin(hits.size(), qsizetype(kShown)))) {
    const ChatSearch::Chat &c = m_chats->at(h.chat);
    const ChatExport::Message &m = c.messages.at(h.message);
    auto *item = new QTreeWidgetItem(
        {when(m), c.name, who(m), ChatSearch::excerpt(what(m), m_query->text())});
    item->setData(0, Qt::UserRole, h.chat);
    item->setData(0, Qt::UserRole + 1, h.message);
    items << item;
  }
  m_list->addTopLevelItems(items);
  if (m_query->text().trimmed().isEmpty()) {
    qsizetype all = 0;
    for (const ChatSearch::Chat &c : std::as_const(*m_chats))
      all += c.messages.size();
    m_status->setText(tr("Chats: %1. Messages: %2. Only what you have exported is "
                         "searched.").arg(m_chats->size()).arg(all));
  } else if (hits.size() > kShown) {
    m_status->setText(tr("Found: %1. The newest %2 are shown.")
                          .arg(hits.size()).arg(kShown));
  } else {
    m_status->setText(tr("Found: %1.").arg(hits.size()));
  }
  if (!items.isEmpty())
    m_list->setCurrentItem(items.first());
}

void ChatSearchDialog::showContext() {
  const QTreeWidgetItem *item = m_list->currentItem();
  m_open->setEnabled(item);
  m_folder->setEnabled(item);
  m_context->clear();
  if (!item)
    return;
  const auto &messages = m_chats->at(item->data(0, Qt::UserRole).toInt()).messages;
  const int at = item->data(0, Qt::UserRole + 1).toInt();
  for (int i = qMax(0, at - 5); i < qMin(int(messages.size()), at + 6); ++i) {
    const ChatExport::Message &m = messages.at(i);
    QTextCharFormat format;
    format.setFontWeight(i == at ? QFont::Bold : QFont::Normal);
    m_context->setCurrentCharFormat(format);
    m_context->appendPlainText(
        QStringLiteral("%1  %2: %3").arg(when(m), who(m), what(m)));
  }
}
