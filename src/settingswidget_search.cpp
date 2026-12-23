// Searching the settings, and remembering which sections are open.
#include "settingswidget.h"

#include "dictionaryrows.h"
#include "ui_settingswidget.h"

#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QTranslator>
#include <QVBoxLayout>

// The accordion headers, in the order they appear. They are the QToolButtons
// carrying an arrow — the same handle the section test uses — so there is no
// second list to keep in step with the one that builds them.
static QList<QToolButton *> sectionHeaders(const QWidget *page) {
  QList<QToolButton *> headers;
  for (auto *tb : page->findChildren<QToolButton *>())
    if (tb->arrowType() == Qt::DownArrow || tb->arrowType() == Qt::RightArrow)
      headers << tb;
  return headers;
}

// ── Searching the page (issue #39) ──────────────────────────────────────────

void SettingsWidget::harvestEnglishText() {
  // Only the translators that actually loaded something are installed and move
  // the visible text off English. main() parents both translators to qApp even
  // when their load() fails (they stay empty and were never installed), so
  // findChildren() alone would report those too — and reinstalling a
  // never-installed empty translator mutates global state for nothing. Filter to
  // the non-empty ones; if none is active the page is already English and there
  // is nothing to remember.
  QList<QTranslator *> active;
  for (QTranslator *t : qApp->findChildren<QTranslator *>())
    if (!t->isEmpty())
      active.append(t);
  if (active.isEmpty())
    return;
  for (QTranslator *t : active)
    qApp->removeTranslator(t);
  ui->retranslateUi(this); // every string is now the form's own English
  for (const QWidget *w : findChildren<QWidget *>()) {
    const QString text = SettingsSearch::textOf(w);
    if (!text.isEmpty())
      m_englishText.insert(w, text);
  }
  for (QTranslator *t : active)
    qApp->installTranslator(t);
  ui->retranslateUi(this); // and back, before anyone has seen otherwise
}

void SettingsWidget::buildSearchBox() {
  m_searchBox = new QLineEdit(ui->headerWidget);
  m_searchBox->setObjectName(QStringLiteral("settingsSearchBox"));
  m_searchBox->setPlaceholderText(tr("Search settings"));
  m_searchBox->setClearButtonEnabled(true);
  m_searchBox->setToolTip(tr(
      "Show only the settings that match. What you find is the setting itself, "
      "working where it stands — not a list to click through. Tooltips are "
      "searched as well as labels, and so are the English names of the settings "
      "when Whatly is running in another language."));
  m_searchBox->setMaximumWidth(260);
  if (auto *header = qobject_cast<QHBoxLayout *>(ui->headerWidget->layout())) {
    header->addStretch(1);
    header->addWidget(m_searchBox);
    header->setContentsMargins(header->contentsMargins().left(), 0, 8, 0);
  }
  // Said in the page rather than in the box, because an empty page with a full
  // search box reads as the page having broken.
  m_searchNothing = new QLabel(ui->scrollAreaWidgetContents);
  m_searchNothing->setObjectName(QStringLiteral("settingsSearchNothing"));
  m_searchNothing->setWordWrap(true);
  m_searchNothing->setVisible(false);
  if (auto *column =
          qobject_cast<QVBoxLayout *>(ui->scrollAreaWidgetContents->layout()))
    column->insertWidget(0, m_searchNothing);

  connect(m_searchBox, &QLineEdit::textChanged, this,
          [this](const QString &text) { applySearch(text); });
}

void SettingsWidget::buildSearchIndex() {
  const QList<QToolButton *> headers = sectionHeaders(this);
  for (QToolButton *header : headers) {
    SearchSection section;
    section.header = header;
    section.wrapper = header->parentWidget();
    // The body is the group box the header opens: makeCollapsible() puts the two
    // in a wrapper of their own, in that order.
    if (section.wrapper)
      for (QGroupBox *box : section.wrapper->findChildren<QGroupBox *>(
               QString(), Qt::FindDirectChildrenOnly))
        section.body = box;
    if (!section.body)
      continue;
    // The title lives on the header, and its English on the group box, which is
    // what carried it when the English was read (makeCollapsible moves the title
    // out of the box and onto the header afterwards).
    section.haystack = header->text() + QLatin1Char(' ') +
                       m_englishText.value(section.body);
    section.rows = SettingsSearch::rowsOf(section.body);
    for (SettingsSearch::Row &row : section.rows)
      for (const QWidget *w : row.widgets) {
        row.haystack += QLatin1Char(' ') + m_englishText.value(w);
        // A row is often a lone widget with the words inside it — a nested group,
        // or a check box with a label of its own — and each of those carried its
        // own English.
        for (const QWidget *child : w->findChildren<QWidget *>())
          row.haystack += QLatin1Char(' ') + m_englishText.value(child);
      }
    m_searchSections << section;
  }
}

void SettingsWidget::applySearch(const QString &query) {
  if (m_searchSections.isEmpty())
    buildSearchIndex();
  const QString trimmed = query.trimmed();
  // A query that is only punctuation or whitespace normalises to nothing, which
  // matches() treats as "match everything" — that must read as an empty box
  // (restore the page), not as a search that force-opens every section.
  const bool searching = !SettingsSearch::normalise(trimmed).isEmpty();

  // Remember the accordion the moment a search starts, so clearing the box is a
  // return and not a rearrangement. Taken here rather than in buildSearchBox()
  // because what matters is how the page stood when the typing began.
  if (searching && !m_searchActive) {
    m_searchWasOpen.clear();
    for (const SearchSection &section : m_searchSections)
      m_searchWasOpen.insert(section.header, section.header->isChecked());
  }

  int found = 0;
  for (const SearchSection &section : m_searchSections) {
    if (!searching) {
      section.wrapper->setVisible(true);
      for (const SettingsSearch::Row &row : section.rows) {
        for (QWidget *w : row.widgets)
          w->setVisible(true);
        if (row.container)
          row.container->setVisible(true);
      }
      if (m_searchWasOpen.contains(section.header))
        section.header->setChecked(m_searchWasOpen.value(section.header));
      continue;
    }
    // A section whose title matches shows everything in it: someone who types
    // "spelling" wants that section, not the three rows that happen to repeat
    // the word.
    const bool wholeSection =
        SettingsSearch::matches(section.haystack, trimmed);
    int hits = 0;
    QHash<QWidget *, bool> groupHasHit; // a group of rows: a form host, a nested group
    for (const SettingsSearch::Row &row : section.rows) {
      const bool hit =
          wholeSection || SettingsSearch::matches(row.haystack, trimmed);
      for (QWidget *w : row.widgets)
        w->setVisible(hit);
      if (row.container)
        groupHasHit[row.container] |= hit;
      if (hit)
        ++hits;
    }
    // An empty titled frame where a group used to be says less than no frame at
    // all, so a group goes with the last of its rows.
    for (auto it = groupHasHit.constBegin(); it != groupHasHit.constEnd(); ++it)
      it.key()->setVisible(it.value());
    found += hits;
    section.wrapper->setVisible(hits > 0);
    if (hits > 0)
      section.header->setChecked(true); // no point finding it behind a closed arrow
  }

  m_searchActive = searching;
  if (m_searchNothing) {
    m_searchNothing->setVisible(searching && found == 0);
    if (searching && found == 0)
      m_searchNothing->setText(
          tr("No setting matches “%1”. Tooltips are searched too, so a plainer "
             "word usually finds it.")
              .arg(trimmed));
  }
}

void SettingsWidget::saveUiState() {
  QSettings &s = SettingsManager::instance().settings();
  QStringList open;
  const QList<QToolButton *> headers = sectionHeaders(this);
  for (int i = 0; i < headers.size(); ++i)
    if (headers[i]->isChecked())
      open << QString::number(i);
  s.setValue(QStringLiteral("ui/settingsSections"), open.join(QLatin1Char(',')));
  s.setValue(QStringLiteral("ui/settingsScroll"),
             ui->scrollArea->verticalScrollBar()->value());
  s.setValue(QStringLiteral("ui/settingsGeometry"), saveGeometry());
  s.setValue(QStringLiteral("ui/settingsWasOpen"), isVisible());
  // Which build wrote it. The sections are stored by position in the accordion,
  // which is only a name for the same section while the accordion is the same:
  // a version that adds one, or reorders them, would have this replayed onto a
  // different list and open the wrong rows.
  s.setValue(QStringLiteral("ui/settingsUiVersion"),
             QString::fromLatin1(VERSIONSTR));
}

void SettingsWidget::restoreUiState() {
  QSettings &s = SettingsManager::instance().settings();
  const QByteArray geom =
      s.value(QStringLiteral("ui/settingsGeometry")).toByteArray();
  if (!geom.isEmpty())
    restoreGeometry(geom);

  // A window's size and place mean the same thing in any version, so they are
  // restored above whatever wrote them. Positions in a list are not: replay them
  // only for the build that wrote them, and after an upgrade let the page open
  // the way a first launch does.
  const bool sameBuild = s.value(QStringLiteral("ui/settingsUiVersion"))
                             .toString() == QString::fromLatin1(VERSIONSTR);
  int offset = 0;
  if (sameBuild) {
    QSet<int> want;
    const QStringList open = s.value(QStringLiteral("ui/settingsSections"))
                                 .toString()
                                 .split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString &n : open)
      want.insert(n.toInt());
    const QList<QToolButton *> headers = sectionHeaders(this);
    for (int i = 0; i < headers.size(); ++i)
      headers[i]->setChecked(want.contains(i));
    offset = s.value(QStringLiteral("ui/settingsScroll"), 0).toInt();
  }

  // Written for one restart and read by it: consumed here, so nothing is left in
  // the file to be replayed by a later launch that never asked for it. The values
  // above are already in hand, the one below by copy.
  for (const QString &key :
       {QStringLiteral("ui/settingsSections"), QStringLiteral("ui/settingsScroll"),
        QStringLiteral("ui/settingsGeometry"),
        QStringLiteral("ui/settingsUiVersion")})
    s.remove(key);

  // The sections have only just been told to open; the scroll range they
  // create does not exist until the layout settles, so the offset is applied
  // one turn of the event loop later.
  QTimer::singleShot(0, this, [this, offset]() {
    ui->scrollArea->verticalScrollBar()->setValue(offset);
  });
}

// What a screen reader says for the controls whose own label is not enough. The
// rest take it from the label beside them, see accessibility.h.
void SettingsWidget::nameControls() {
  const auto joined = [](const QString &a, const QString &b) {
    return a + QStringLiteral(": ") + b;
  };
  ui->notificationCombo->setAccessibleName(tr("Notification style"));
  ui->dndStartTimeEdit->setAccessibleName(
      joined(ui->dndCheckBox->text(), ui->dndFromLabel->text()));
  ui->dndEndTimeEdit->setAccessibleName(
      joined(ui->dndCheckBox->text(), ui->dndToLabel->text()));
  ui->suspendAfterSpinBox->setAccessibleName(ui->suspendInactiveAccountsCheckBox->text());
  ui->jsAddonsList->setAccessibleName(ui->groupBoxJsAddons->title());
  ui->cannedList->setAccessibleName(ui->groupBoxCanned->title());
  // The two rows of zoom buttons look the same without the text before them.
  const auto zoom = [&](const QLabel *row, std::initializer_list<QWidget *> buttons) {
    for (QWidget *b : buttons)
      b->setAccessibleName(joined(row->text(), b->toolTip()));
  };
  zoom(ui->label_15, {ui->zoomMinus, ui->zoomPlus, ui->zoomReset});
  zoom(ui->label_17, {ui->zoomMinusMaximized, ui->zoomPlusMaximized, ui->zoomResetMaximized});
}
