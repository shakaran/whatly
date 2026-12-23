#include "bulkexport.h"
#include "settingsmanager.h"

#include <QCheckBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <algorithm>

namespace {

const char kState[] = "whatly-export.json";
constexpr int kPage = 500;

QString js(const QString &s) {
  const QString a = QString::fromUtf8(
      QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact));
  return a.mid(1, a.size() - 2);
}

// Loads the chat's history back to SINCE and leaves the messages in
// window.__whatlyBulk, for the scripts below to pick up in pieces.
QString loadScript(const QString &id, qint64 since) {
  return QStringLiteral(R"JS(
(function () {
  var ID = %1, SINCE = %2;
  var job = window.__whatlyBulk = { status: 'running', count: 0, records: [], models: [] };
  var SKIP = ['e2e_notification', 'notification_template', 'notification', 'gp2',
              'protocol', 'broadcast_notification', 'ciphertext', 'debug'];
  var TYPES = { chat: 'text', ptt: 'audio', revoked: 'deleted', call_log: 'call',
                vcard: 'contact', multi_vcard: 'contact', poll_creation: 'poll' };
  var FILES = ['image', 'video', 'audio', 'sticker', 'document'];
  function sleep(ms) { return new Promise(function (r) { setTimeout(r, ms); }); }
  function soon(p, ms) {
    return Promise.race([p, sleep(ms).then(function () { throw new Error('timeout'); })]);
  }
  function sender(m, chat) {
    if (m.id.fromMe) return '';
    if (chat.id.server !== 'g.us') return chat.formattedTitle || '';
    var s = m.senderObj || {}, name = '';
    try { name = window.require('WAWebFrontendContactGetters').getFormattedName(s); }
    catch (e) {}
    return name || s.name || s.pushname || m.notifyName || '';
  }
  function record(m, chat) {
    var type = TYPES[m.type] || m.type, file = FILES.indexOf(type) >= 0;
    // The body of anything with a file is a thumbnail, not text.
    var text = type === 'text' ? m.body : type === 'poll' ? m.pollName
      : type === 'contact' ? m.vcardFormattedName : m.caption;
    if (type === 'document' && text === m.filename) text = '';
    return { id: m.id._serialized, t: m.t, dir: m.id.fromMe ? 'out' : 'in',
             sender: sender(m, chat), type: type, text: String(text || ''),
             file: file, mime: m.mimetype || '', name: m.filename || '',
             size: m.size || 0 };
  }
  (async function () {
    var chat = window.require('WAWebChatCollection').ChatCollection.getModelsArray()
      .filter(function (c) { return c.id._serialized === ID; })[0];
    if (!chat) throw new Error('chat not found');
    var load = window.require('WAWebChatLoadMessages').loadEarlierMsgs;
    var all = function () { return chat.msgs.getModelsArray(); };
    // WhatsApp does not always say that it has no more: it just gives nothing.
    for (var empty = 0; empty < 3;) {
      if (window.__whatlyBulk !== job) return;
      var state = chat.msgs.msgLoadState;
      if (state && state.noEarlierMsgs) break;
      if (all().length && all()[0].t < SINCE) break;
      var got = await soon(load({ chat: chat }), 30000);
      job.count = all().length;
      if (got && got.length) empty = 0;
      else { empty++; await sleep(300); }
    }
    all().slice().sort(function (a, b) { return a.t - b.t; }).forEach(function (m) {
      if (m.t < SINCE || SKIP.indexOf(m.type) >= 0) return;
      job.models.push(m);
      job.records.push(record(m, chat));
    });
    job.count = job.records.length;
    job.status = 'done';
  })().catch(function (e) {
    job.error = String((e && e.message) || e);
    job.status = 'error';
  });
})();
)JS")
      .arg(js(id))
      .arg(since);
}

const char kStatus[] = R"JS(
(function () {
  var j = window.__whatlyBulk;
  return JSON.stringify(j ? { status: j.status, count: j.count, error: j.error || '' }
                          : { status: 'none' });
})();
)JS";

QString pageScript(int from) {
  return QStringLiteral("JSON.stringify(window.__whatlyBulk"
                        " ? window.__whatlyBulk.records.slice(%1, %2) : null)")
      .arg(from)
      .arg(from + kPage);
}

QString mediaScript(int i) {
  return QStringLiteral(R"JS(
(function () {
  var job = window.__whatlyBulk, m = job && job.models[%1];
  if (!job) return;
  var out = job.media = { status: 'running', data: '' };
  var stop = new AbortController();
  var timer = setTimeout(function () { stop.abort(); out.status = 'error'; }, 120000);
  var quiet = { addAnnotations: function () { return quiet; },
                addPoint: function () { return quiet; } };
  (async function () {
    if (!m.directPath || !m.mediaKey || m.size > 200e6) throw new Error('no file');
    var bytes = await window.require('WAWebDownloadManager').downloadManager
      .downloadAndMaybeDecrypt({
        directPath: m.directPath, encFilehash: m.encFilehash, filehash: m.filehash,
        mediaKey: m.mediaKey, mediaKeyTimestamp: m.mediaKeyTimestamp, type: m.type,
        signal: stop.signal, downloadQpl: quiet });
    var url = await new Promise(function (ok, no) {
      var r = new FileReader();
      r.onload = function () { ok(r.result); };
      r.onerror = no;
      r.readAsDataURL(new Blob([bytes]));
    });
    if (out.status !== 'running') return;
    out.data = url.slice(url.indexOf(',') + 1);
    out.status = 'done';
  })().catch(function () { out.status = 'error'; })
    .then(function () { clearTimeout(timer); });
})();
)JS")
      .arg(i);
}

// '' while it runs; '!' when there is no file; otherwise the file in base64.
const char kTakeMedia[] = R"JS(
(function () {
  var j = window.__whatlyBulk, m = j && j.media;
  if (!m || m.status === 'error') return '!';
  if (m.status !== 'done') return '';
  j.media = null;
  return m.data || '!';
})();
)JS";

bool save(const QString &path, const QByteArray &data) {
  QSaveFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit();
}

QByteArray load(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// The same message always gets the same name, so a second export finds it.
QString mediaName(const QJsonObject &r) {
  const QString date = QDateTime::fromSecsSinceEpoch(r.value("t").toInteger())
                           .toString(QStringLiteral("yyyyMMdd"));
  const QString tail =
      ChatExport::sanitizeFileName(r.value("id").toString()).right(8);
  const QString own = r.value("name").toString();
  return date + QLatin1Char('_') + tail +
         (own.isEmpty()
              ? ChatExport::extForMime(
                    r.value("mime").toString().section(QLatin1Char(';'), 0, 0))
              : QLatin1Char('_') + ChatExport::sanitizeFileName(own.right(100)));
}

} // namespace

BulkExporter::BulkExporter(QWebEnginePage *page, QObject *parent)
    : QObject(parent), m_page(page) {}

QString BulkExporter::listScript() {
  // A locked chat is one its owner hid; it stays hidden here.
  return QStringLiteral(R"JS(
(function () {
  try {
    return JSON.stringify(window.require('WAWebChatCollection').ChatCollection
      .getModelsArray().filter(function (c) {
        return ['c.us', 'lid', 'g.us'].indexOf(c.id.server) >= 0 && !c.isLocked &&
               c.formattedTitle;
      }).sort(function (a, b) { return (b.t || 0) - (a.t || 0); })
      .map(function (c) { return { id: c.id._serialized, name: c.formattedTitle }; }));
  } catch (e) { return ''; }
})();
)JS");
}

void BulkExporter::run(const QString &script,
                       std::function<void(const QVariant &)> then) {
  if (!m_page)
    return done(tr("The account was closed."));
  const QPointer<BulkExporter> self(this);
  const int generation = m_generation;
  m_page->runJavaScript(script, [self, generation, then](const QVariant &v) {
    if (self && self->m_generation == generation)
      then(v);
  });
}

void BulkExporter::later(void (BulkExporter::*step)()) {
  const int generation = m_generation;
  QTimer::singleShot(250, this, [this, step, generation] {
    if (m_generation == generation)
      (this->*step)();
  });
}

void BulkExporter::start(const QList<Chat> &chats, const Options &options) {
  if (m_running)
    return;
  m_running = true;
  m_queue = chats;
  m_options = options;
  nextChat();
}

void BulkExporter::cancel() {
  if (!m_running)
    return;
  ++m_generation;
  m_running = false;
  m_queue.clear();
  if (m_page)
    m_page->runJavaScript(QStringLiteral("window.__whatlyBulk = null;"));
  emit finished();
}

void BulkExporter::nextChat() {
  if (m_queue.isEmpty()) {
    m_running = false;
    if (m_page)
      m_page->runJavaScript(QStringLiteral("window.__whatlyBulk = null;"));
    emit finished();
    return;
  }
  m_chat = m_queue.takeFirst();
  m_records = {};
  m_messages.clear();
  m_before.clear();
  m_at = 0;
  const QString error = prepareFolder();
  if (!error.isEmpty())
    return done(error);
  // The last second again: another message may have come in it.
  const qint64 since =
      m_options.onlyNew && !m_before.isEmpty() ? m_before.last().t : 0;
  emit progress(m_chat.id, 0);
  run(loadScript(m_chat.id, since),
      [this](const QVariant &) { later(&BulkExporter::pollMessages); });
}

QString BulkExporter::prepareFolder() {
  const QString base = ChatExport::sanitizeFileName(m_chat.name);
  for (int n = 1; n < 1000; ++n) {
    m_folder = m_options.dir + QLatin1Char('/') + base +
               (n > 1 ? QStringLiteral(" (%1)").arg(n) : QString());
    const QString state = m_folder + QLatin1Char('/') + QLatin1String(kState);
    if (!QFileInfo::exists(m_folder)) {
      const QJsonObject o{{QStringLiteral("chat"), m_chat.id}};
      if (!QDir().mkpath(m_folder) || !save(state, QJsonDocument(o).toJson()))
        return tr("The folder could not be created.");
      return QString();
    }
    // Two chats may share a name, and a folder may be someone else's.
    if (QJsonDocument::fromJson(load(state)).object().value("chat").toString() !=
        m_chat.id)
      continue;
    const QString path = m_folder + QStringLiteral("/chat.json");
    if (QFileInfo::exists(path)) {
      const QJsonDocument doc = QJsonDocument::fromJson(load(path));
      if (!doc.isArray())
        return tr("The previous export could not be read, so it was left alone.");
      m_before = ChatExport::parseJson(doc.array());
    }
    return QString();
  }
  return tr("The folder could not be created.");
}

void BulkExporter::pollMessages() {
  run(QString::fromLatin1(kStatus), [this](const QVariant &v) {
    const QJsonObject o = QJsonDocument::fromJson(v.toString().toUtf8()).object();
    const QString status = o.value("status").toString();
    if (status == QLatin1String("running")) {
      emit progress(m_chat.id, o.value("count").toInt());
      return later(&BulkExporter::pollMessages);
    }
    if (status == QLatin1String("done"))
      return readPage();
    done(status == QLatin1String("error") ? o.value("error").toString()
                                          : tr("WhatsApp was reloaded."));
  });
}

void BulkExporter::readPage() {
  run(pageScript(int(m_records.size())), [this](const QVariant &v) {
    const QJsonDocument doc = QJsonDocument::fromJson(v.toString().toUtf8());
    if (!doc.isArray())
      return done(tr("WhatsApp was reloaded."));
    const QJsonArray page = doc.array();
    for (const QJsonValue &r : page)
      m_records.append(r);
    if (page.size() == kPage)
      return readPage();
    nextMedia();
  });
}

void BulkExporter::nextMedia() {
  // A file already there from an earlier export is not downloaded again.
  while (m_at < m_records.size()) {
    const QJsonObject r = m_records.at(m_at).toObject();
    ChatExport::Message m;
    m.id = r.value("id").toString();
    m.t = r.value("t").toInteger();
    m.ts = QDateTime::fromSecsSinceEpoch(m.t).toString(
        QStringLiteral("HH:mm, d/M/yyyy"));
    m.sender = r.value("sender").toString();
    m.direction = r.value("dir").toString();
    m.type = r.value("type").toString();
    m.text = r.value("text").toString();
    if (r.value("file").toBool()) {
      m.mediaFile = mediaName(r);
      if (!QFileInfo::exists(m_folder + QStringLiteral("/media/") + m.mediaFile)) {
        if (m_options.media) {
          m_messages.append(m);
          emit progress(m_chat.id, m_at + 1);
          return run(mediaScript(m_at),
                     [this](const QVariant &) { later(&BulkExporter::pollMedia); });
        }
        m.mediaFile.clear();
        m.mediaMissing = true;
      }
    }
    m_messages.append(m);
    ++m_at;
  }
  write();
}

void BulkExporter::pollMedia() {
  run(QString::fromLatin1(kTakeMedia), [this](const QVariant &v) {
    const QString data = v.toString();
    if (data.isEmpty())
      return later(&BulkExporter::pollMedia);
    ChatExport::Message &m = m_messages.last();
    const QString dir = m_folder + QStringLiteral("/media");
    if (data == QLatin1String("!")) {
      m.mediaFile.clear();
      m.mediaMissing = true;
    } else if (!QDir().mkpath(dir) ||
               !save(dir + QLatin1Char('/') + m.mediaFile,
                     QByteArray::fromBase64(data.toLatin1()))) {
      return done(tr("The files could not be written."));
    }
    ++m_at;
    nextMedia();
  });
}

void BulkExporter::write() {
  QHash<QString, int> known;
  QList<ChatExport::Message> all = m_before;
  for (int i = 0; i < all.size(); ++i)
    known.insert(all.at(i).id, i);
  int added = 0;
  for (const ChatExport::Message &m : m_messages) {
    const auto it = known.constFind(m.id);
    if (it == known.constEnd()) {
      all.append(m);
      ++added;
    } else if (all.at(*it).mediaMissing && !m.mediaMissing) {
      all[*it] = m; // its file could be had this time
    }
  }
  std::stable_sort(all.begin(), all.end(),
                   [](const auto &a, const auto &b) { return a.t < b.t; });
  // chat.json last: it is what the next export starts from.
  if (!save(m_folder + QStringLiteral("/chat.txt"),
            ChatExport::buildTranscript(m_chat.name, all).toUtf8()) ||
      !save(m_folder + QStringLiteral("/chat.json"), ChatExport::buildJson(all)))
    return done(tr("The files could not be written."));
  emit chatDone(m_chat.id, added, QString());
  nextChat();
}

void BulkExporter::done(const QString &error) {
  if (!m_running)
    return;
  emit chatDone(m_chat.id, 0, error);
  if (m_page)
    return nextChat();
  cancel();
}

BulkExportDialog::BulkExportDialog(QWebEnginePage *page, QWidget *parent)
    : QDialog(parent), m_exporter(new BulkExporter(page, this)) {
  setWindowTitle(tr("Export several chats"));
  resize(520, 600);
  QSettings &s = SettingsManager::instance().settings();
  auto *top = new QVBoxLayout(this);
  auto *note = new QLabel(
      tr("Each chat goes to its own folder. The chats are not opened or marked as "
         "read. Messages that WhatsApp keeps only on your phone are left out."));
  note->setWordWrap(true);
  top->addWidget(note);

  m_filter = new QLineEdit;
  m_filter->setPlaceholderText(tr("Filter chats"));
  m_filter->setClearButtonEnabled(true);
  auto *all = new QPushButton(tr("Select all"));
  auto *none = new QPushButton(tr("Select none"));
  auto *row = new QHBoxLayout;
  row->addWidget(m_filter, 1);
  row->addWidget(all);
  row->addWidget(none);
  top->addLayout(row);

  m_list = new QListWidget;
  m_list->setAccessibleName(tr("Chats"));
  top->addWidget(m_list, 1);

  m_onlyNew = new QCheckBox(tr("Only what is new since the last export"));
  m_onlyNew->setChecked(s.value(QStringLiteral("export/onlyNew"), true).toBool());
  m_media = new QCheckBox(tr("Include photos, videos, audio and documents"));
  m_media->setChecked(s.value(QStringLiteral("export/media"), true).toBool());
  top->addWidget(m_onlyNew);
  top->addWidget(m_media);

  m_folder = new QLineEdit(QDir::toNativeSeparators(
      s.value(QStringLiteral("export/dir"),
              QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) +
                  QStringLiteral("/Whatly"))
          .toString()));
  m_folder->setReadOnly(true);
  m_folder->setAccessibleName(tr("Folder"));
  auto *change = new QPushButton(tr("Change…"));
  row = new QHBoxLayout;
  row->addWidget(m_folder, 1);
  row->addWidget(change);
  top->addLayout(row);

  m_status = new QLabel;
  m_status->setWordWrap(true);
  top->addWidget(m_status);

  m_export = new QPushButton(tr("Export"));
  m_export->setObjectName(QStringLiteral("export"));
  m_export->setDefault(true);
  m_open = new QPushButton(tr("Open folder"));
  auto *close = new QPushButton(tr("Close"));
  row = new QHBoxLayout;
  row->addWidget(m_open);
  row->addStretch();
  row->addWidget(m_export);
  row->addWidget(close);
  top->addLayout(row);

  const auto check = [this](Qt::CheckState state) {
    for (int i = 0; i < m_list->count(); ++i)
      if (!m_list->item(i)->isHidden())
        m_list->item(i)->setCheckState(state);
  };
  connect(all, &QPushButton::clicked, this, [check] { check(Qt::Checked); });
  connect(none, &QPushButton::clicked, this, [check] { check(Qt::Unchecked); });
  connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
    for (int i = 0; i < m_list->count(); ++i)
      m_list->item(i)->setHidden(
          !m_list->item(i)->text().contains(text, Qt::CaseInsensitive));
  });
  connect(m_list, &QListWidget::itemChanged, this, &BulkExportDialog::refresh);
  connect(change, &QPushButton::clicked, this, [this] {
    const QString dir = QFileDialog::getExistingDirectory(
        this, tr("Choose a folder for the exported chats"), m_folder->text());
    if (!dir.isEmpty())
      m_folder->setText(QDir::toNativeSeparators(dir));
  });
  connect(m_open, &QPushButton::clicked, this, [this] {
    QDesktopServices::openUrl(
        QUrl::fromLocalFile(QDir::fromNativeSeparators(m_folder->text())));
  });
  connect(close, &QPushButton::clicked, this, &QDialog::reject);
  connect(m_export, &QPushButton::clicked, this, [this] {
    m_exporter->isRunning() ? m_exporter->cancel() : begin();
  });

  const auto nameOf = [this](const QString &id) {
    for (int i = 0; i < m_list->count(); ++i)
      if (m_list->item(i)->data(Qt::UserRole).toString() == id)
        return m_list->item(i)->text();
    return id;
  };
  connect(m_exporter, &BulkExporter::progress, this,
          [this, nameOf](const QString &id, int messages) {
            m_status->setText(tr("%1: %2 messages").arg(nameOf(id)).arg(messages));
          });
  connect(m_exporter, &BulkExporter::chatDone, this,
          [this, nameOf](const QString &id, int messages, const QString &error) {
            m_messages += messages;
            if (error.isEmpty())
              ++m_done;
            else
              m_failed << nameOf(id) + QStringLiteral(": ") + error;
          });
  connect(m_exporter, &BulkExporter::finished, this, [this] {
    QString text =
        tr("Chats exported: %1. New messages: %2.").arg(m_done).arg(m_messages);
    if (!m_failed.isEmpty())
      text += QLatin1Char('\n') + tr("Not exported:") + QLatin1Char('\n') +
              m_failed.join(QLatin1Char('\n'));
    m_status->setText(text);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    refresh();
  });

  refresh();
  const QPointer<BulkExportDialog> self(this);
  page->runJavaScript(BulkExporter::listScript(), [self](const QVariant &v) {
    if (self)
      self->fill(v.toString());
  });
}

void BulkExportDialog::fill(const QString &json) {
  const QJsonArray chats = QJsonDocument::fromJson(json.toUtf8()).array();
  for (const QJsonValue &v : chats) {
    auto *item = new QListWidgetItem(v[QLatin1String("name")].toString(), m_list);
    item->setData(Qt::UserRole, v[QLatin1String("id")].toString());
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setCheckState(Qt::Unchecked);
  }
  if (chats.isEmpty())
    m_status->setText(
        tr("WhatsApp did not give the list of chats. Wait until it has loaded."));
  refresh();
}

void BulkExportDialog::refresh() {
  const bool running = m_exporter->isRunning();
  bool any = false;
  for (int i = 0; i < m_list->count(); ++i)
    any = any || m_list->item(i)->checkState() == Qt::Checked;
  m_export->setText(running ? tr("Stop") : tr("Export"));
  m_export->setEnabled(running || any);
  m_list->setEnabled(!running);
  m_open->setEnabled(QFileInfo::exists(m_folder->text()));
}

void BulkExportDialog::begin() {
  QSettings &s = SettingsManager::instance().settings();
  BulkExporter::Options o;
  o.dir = QDir::fromNativeSeparators(m_folder->text());
  o.media = m_media->isChecked();
  o.onlyNew = m_onlyNew->isChecked();
  s.setValue(QStringLiteral("export/dir"), o.dir);
  s.setValue(QStringLiteral("export/media"), o.media);
  s.setValue(QStringLiteral("export/onlyNew"), o.onlyNew);
  QList<BulkExporter::Chat> chats;
  for (int i = 0; i < m_list->count(); ++i)
    if (m_list->item(i)->checkState() == Qt::Checked)
      chats.append({m_list->item(i)->data(Qt::UserRole).toString(),
                    m_list->item(i)->text()});
  m_messages = m_done = 0;
  m_failed.clear();
  m_exporter->start(chats, o);
  refresh();
}

void BulkExportDialog::reject() {
  m_exporter->cancel();
  QDialog::reject();
}
