// Spell checking and its dictionaries.
#include "settingswidget.h"

#include "dictionaries.h"
#include "dictionaryrows.h"
#include "ui_settingswidget.h"

#include <QAbstractItemView>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTimer>

// The dictionaries are whatever .bdic files the build installed, so a new
// language needs no code change here.
void SettingsWidget::populateSpellCheck() {
  const QStringList available = Dictionaries::availableDictionaries();

  ui->spellCheckCheckBox->blockSignals(true);
  ui->spellCheckCheckBox->setChecked(
      SettingsManager::instance()
          .settings()
          .value("spellCheckEnabled", true)
          .toBool() &&
      !available.isEmpty());
  // Nothing to spell-check with is worth saying plainly, rather than offering a
  // switch that cannot do anything.
  ui->spellCheckCheckBox->setEnabled(!available.isEmpty());
  ui->spellCheckCheckBox->setText(
      available.isEmpty()
          ? tr("Spell checker (no dictionaries installed)")
          : tr("Check spelling as I type"));
  ui->spellCheckCheckBox->blockSignals(false);

  syncSpellCheckRows();
}

// The picker's list, which is also where dictionaries are got and got rid of
// (issue #46): one row per language, carrying the tick that says spelling is
// checked against it and the one button its state allows. See DictionaryRows for
// what a row is, DictionaryRowDelegate for how it is drawn, and eventFilter() for
// the click that presses its button.
void SettingsWidget::syncSpellCheckRows() {
  auto *combo = ui->spellCheckLanguageComboBox;
  combo->blockSignals(true);
  if (!combo->isEditable()) {
    combo->setEditable(true);
    combo->lineEdit()->setReadOnly(true);
    combo->lineEdit()->setFocusPolicy(Qt::NoFocus);
    // Being editable is what lets it show a summary instead of one entry's text,
    // and it is also why clicking the box did nothing: an editable combo opens its
    // list from the arrow alone. See eventFilter().
    combo->lineEdit()->installEventFilter(this);
  }
  if (!m_spellRows) {
    m_spellRows = new QStandardItemModel(combo);
    combo->setModel(m_spellRows);
    connect(m_spellRows, &QStandardItemModel::itemChanged, this,
            [this](QStandardItem *) {
              if (m_spellRowsSyncing)
                return; // this refresh's own writing, not the user ticking
              saveSpellCheckLanguages();
            });
    if (QAbstractItemView *view = combo->view()) {
      view->setItemDelegate(new DictionaryRowDelegate(view));
      // The clicks: a tick that must not dismiss the list, and the row's button.
      view->viewport()->installEventFilter(this);
    }
  }

  const QStringList installed = Dictionaries::availableDictionaries();
  QStringList removable;
  for (const QString &code : installed)
    if (DictionaryManager::isRemovable(code))
      removable << code; // a real download, not a symlink into the bundle
  const QStringList selected = Dictionaries::selectedDictionaries();
  const QList<DictionaryRows::Row> rows =
      DictionaryRows::build(installed, removable, m_dictCatalog);

  // Updated in place rather than rebuilt: this list is usually open while a
  // download finishes on it or a language is deleted from it, and handing the
  // combo a new model would pull the list out from under the pointer. Rows are
  // matched by their code, so a row that appears or goes finds its own place.
  m_spellRowsSyncing = true;
  for (int i = 0; i < rows.size(); ++i) {
    const DictionaryRows::Row &row = rows.at(i);
    int at = -1;
    for (int j = i; j < m_spellRows->rowCount(); ++j)
      if (m_spellRows->item(j)->data(DictionaryRows::CodeRole).toString() ==
          row.code) {
        at = j;
        break;
      }
    QStandardItem *item = nullptr;
    if (at < 0) {
      item = new QStandardItem;
      m_spellRows->insertRow(i, item);
    } else {
      if (at != i)
        m_spellRows->insertRow(i, m_spellRows->takeRow(at));
      item = m_spellRows->item(i);
    }

    // A download in flight keeps its per-cent, and one that failed keeps saying so
    // until it is tried again or the language arrives some other way.
    const QVariant was = item->data(DictionaryRows::ProgressRole);
    int progress = DictionaryRows::Idle;
    if (m_dictManager && m_dictManager->isDownloading(row.code))
      progress = was.isValid() ? was.toInt() : 0;
    else if (!row.installed && was.toInt() == DictionaryRows::Failed)
      progress = DictionaryRows::Failed;

    item->setData(row.label, Qt::DisplayRole);
    item->setData(row.code, DictionaryRows::CodeRole);
    item->setData(row.installed, DictionaryRows::InstalledRole);
    item->setData(static_cast<int>(row.action), DictionaryRows::ActionRole);
    item->setData(row.downloadSize, DictionaryRows::SizeRole);
    item->setData(progress, DictionaryRows::ProgressRole);
    if (progress != DictionaryRows::Failed) // that one carries the reason
      item->setData(DictionaryRows::tooltip(row), Qt::ToolTipRole);
    item->setCheckState(row.installed && selected.contains(row.code)
                            ? Qt::Checked
                            : Qt::Unchecked);
    // A language that is not on disk cannot be checked against, so its row is
    // greyed and its download arrow is the only thing on it that does anything.
    item->setFlags(row.installed ? (Qt::ItemIsEnabled | Qt::ItemIsUserCheckable)
                                 : Qt::ItemIsUserCheckable);
  }
  while (m_spellRows->rowCount() > rows.size())
    m_spellRows->removeRow(m_spellRows->rowCount() - 1); // languages that went

  // Nothing downloadable, and a reason for it: one row saying so, which is also
  // the retry. Without it a failed fetch left a list of whatever is installed and
  // no hint that thirty more languages were meant to be in it.
  if (m_dictCatalog.isEmpty() && !m_dictCatalogError.isEmpty()) {
    auto *notice = new QStandardItem(
        tr("Downloadable languages unavailable — click to try again"));
    notice->setToolTip(m_dictCatalogError);
    notice->setData(QString(), DictionaryRows::CodeRole); // no language of its own
    notice->setData(false, DictionaryRows::InstalledRole);
    notice->setData(static_cast<int>(DictionaryRows::Action::None),
                    DictionaryRows::ActionRole);
    notice->setData(DictionaryRows::Idle, DictionaryRows::ProgressRole);
    notice->setFlags(Qt::ItemIsEnabled); // clickable, but nothing to tick
    m_spellRows->appendRow(notice);
  }
  m_spellRowsSyncing = false;

  // Reads as single-choice at a glance, but it is a multi-select and a dictionary
  // manager besides: say so, since neither shows until the list is open.
  combo->setToolTip(tr("Tick the languages to check spelling against. Each row "
                       "downloads or deletes its dictionary."));
  keepTheSpinnersTurning(); // a download that landed leaves nothing to turn

  // Live even when spelling is not being checked, and when nothing is installed at
  // all: this is where a dictionary is fetched, so locking it would leave whoever
  // has none no way to get one.
  combo->setEnabled(m_spellRows->rowCount() > 0);
  combo->blockSignals(false);
  updateSpellCheckSummary();
}

// A download's per-cent on the row it belongs to, or DictionaryRows::Failed with
// the reason on the tooltip. Nothing happens for a language the list is not
// showing, which is the case while Settings has never been opened.
void SettingsWidget::setSpellCheckRowProgress(const QString &code, int progress,
                                              const QString &error) {
  if (!m_spellRows)
    return;
  for (int i = 0; i < m_spellRows->rowCount(); ++i) {
    QStandardItem *item = m_spellRows->item(i);
    if (item->data(DictionaryRows::CodeRole).toString() != code)
      continue;
    m_spellRowsSyncing = true;
    item->setData(progress, DictionaryRows::ProgressRole);
    if (!error.isEmpty())
      item->setData(item->data(Qt::ToolTipRole).toString() +
                        QLatin1Char('\n') + error,
                    Qt::ToolTipRole);
    m_spellRowsSyncing = false;
    break;
  }
  keepTheSpinnersTurning();
}

// A spinner is only a spinner if something repaints it. Setting a row's data marks
// the view dirty once, which would leave a still arc for the whole download — so
// nudge the list while any row is waiting, and stop the moment none is.
void SettingsWidget::keepTheSpinnersTurning() {
  bool waiting = false;
  if (m_spellRows)
    for (int i = 0; i < m_spellRows->rowCount() && !waiting; ++i)
      waiting = m_spellRows->item(i)->data(DictionaryRows::ProgressRole).toInt() >= 0;

  if (!waiting) {
    if (m_spellSpin)
      m_spellSpin->stop();
    return;
  }
  if (!m_spellSpin) {
    m_spellSpin = new QTimer(this);
    m_spellSpin->setInterval(60); // about as fast as an eye reads movement
    connect(m_spellSpin, &QTimer::timeout, this, [this]() {
      QAbstractItemView *view = ui->spellCheckLanguageComboBox->view();
      if (view && view->isVisible())
        view->viewport()->update();
    });
  }
  if (!m_spellSpin->isActive())
    m_spellSpin->start();
}

// Ask for the list of downloadable languages, counting the attempt so a fetch that
// keeps failing stops retrying and says so instead.
void SettingsWidget::fetchDictionaryCatalog() {
  if (!m_dictManager)
    return;
  ++m_dictCatalogTries;
  m_dictManager->fetchCatalog();
}

// Fetch one language's dictionary, named by its row. Only a catalogued language
// can be fetched: the file has to come from somewhere, and the manifest is what
// says how big it is and what it should hash to.
void SettingsWidget::downloadDictionary(const QString &code) {
  if (!m_dictManager)
    return;
  for (const DictionaryEntry &entry : m_dictCatalog)
    if (entry.code == code) {
      setSpellCheckRowProgress(code, 0);
      m_dictManager->download(entry);
      return;
    }
}

// Delete one language's dictionary from disk. The tick is deliberately left where
// it was: the stored list keeps the language and selectedDictionaries() drops what
// is not on disk, so downloading it again restores the choice rather than making
// the user find it a second time.
void SettingsWidget::deleteDictionary(const QString &code) {
  if (!m_dictManager || !m_dictManager->remove(code))
    return;
  populateSpellCheck();
  emit spellCheckChanged();
}

// The combo shows a summary of what is checked rather than one entry's text.
void SettingsWidget::updateSpellCheckSummary() {
  const QStringList selected = Dictionaries::selectedDictionaries();
  QString text;
  const QString focus = Dictionaries::focusedDictionary();
  if (selected.isEmpty())
    text = tr("Choose languages\u2026"); // hints the picker takes several
  else if (selected.size() == 1)
    text = selected.first();
  else if (!focus.isEmpty())
    // Ticked three and checking against one of them: saying "3 languages" here
    // would be a half-truth, and the checker's behaviour the puzzling half.
    text = tr("%1 of %2 chosen").arg(focus).arg(selected.size());
  else
    text = tr("%1 languages").arg(selected.size());
  ui->spellCheckLanguageComboBox->setCurrentText(text);
  // A non-editable combo ignores setCurrentText, so also set it as the
  // placeholder-style display via the line edit if one exists.
  if (ui->spellCheckLanguageComboBox->lineEdit())
    ui->spellCheckLanguageComboBox->lineEdit()->setText(text);
}

void SettingsWidget::saveSpellCheckLanguages() {
  const QStringList installed = Dictionaries::availableDictionaries();
  const QStringList stored = SettingsManager::instance()
                                 .settings()
                                 .value(QStringLiteral("spellCheckLanguages"))
                                 .toStringList();
  const auto ticked = [this](const QString &code) {
    if (!m_spellRows)
      return false;
    for (int i = 0; i < m_spellRows->rowCount(); ++i)
      if (m_spellRows->item(i)->data(DictionaryRows::CodeRole).toString() == code)
        return m_spellRows->item(i)->checkState() == Qt::Checked;
    return false;
  };

  QStringList chosen;
  // What was already stored, in the order it was stored in, so ticking one box does
  // not shuffle the lap Ctrl+Alt+S walks. A language that is not on disk keeps its
  // place: its row cannot be ticked, and dropping it here would lose the choice for
  // good — Dictionaries::selectedDictionaries() leaves it out of what Chromium is
  // given, and downloading it again brings the tick back.
  for (const QString &code : stored)
    if (!installed.contains(code) || ticked(code))
      chosen << code;
  // Then whatever was ticked since, in the order the list shows them.
  if (m_spellRows)
    for (int i = 0; i < m_spellRows->rowCount(); ++i) {
      const QString code =
          m_spellRows->item(i)->data(DictionaryRows::CodeRole).toString();
      if (m_spellRows->item(i)->checkState() == Qt::Checked &&
          !chosen.contains(code))
        chosen << code;
    }
  SettingsManager::instance().settings().setValue("spellCheckLanguages", chosen);
  updateSpellCheckSummary();
  emit spellCheckChanged();
}

void SettingsWidget::on_spellCheckCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("spellCheckEnabled", checked);
  // The list stays open for business with the checker switched off: it is also
  // where dictionaries are downloaded and deleted, and someone who has none would
  // otherwise have no way to get one.
  emit spellCheckChanged();
}
