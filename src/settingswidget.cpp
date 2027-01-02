#include "accessibility.h"
#include "settingswidget.h"
#include "speechsettings.h"
#include "diagnostics.h"
#include "ui_settingswidget.h"

#include "mainwindow.h"
#include <QRegularExpression>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QDialogButtonBox>
#include <QDebug>
#include <QFileDialog>
#include <QScreen>
#include <QStandardPaths>
#include <QDir>
#include <QLocale>
#include <QMessageBox>
#include <QApplication>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleOptionComboBox>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QCheckBox>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QScrollBar>
#include <QTimer>
#include <QLabel>
#include <QPropertyAnimation>

#include "automatictheme.h"
#include "dictionaries.h"
#include "dictionaryrows.h"
#include "chatliststrip.h"
#include "privacyblur.h"
#include "mutedstatus.h"
#include "performance.h"
#include "autostart.h"
#include "customjs.h"
#include "customtitlebar.h"
#include "notificationrules.h"
#include "updatechecker.h"
#include "storageinfo.h"
#include "shortcuts.h"
#include "backup.h"
#include "downloadfolders.h"
#include "linkcleaner.h"
#include "mediatest.h"
#include "sealedfile.h"
#include "screenlock.h"
#include "focusmode.h"
#include "hdmedia.h"
#include "undosend.h"

#include <QInputDialog>
#include <QTime>
#include <QFormLayout>
#include <QKeySequenceEdit>

static int themeIndexFromSettings() {
  return SettingsManager::instance()
                     .settings()
                     .value("windowTheme", "light")
                     .toString() == QLatin1String("dark")
             ? kThemeIndexDark
             : kThemeIndexLight;
}

extern QString defaultUserAgentStr;
extern int defaultAppAutoLockDuration;
extern bool defaultAppAutoLock;
extern double defaultZoomFactorMaximized;

namespace {
// Qt leaves room for the arrow on the right in right-to-left languages, but
// draws it on the left all the same. Here it goes in its room.
class SectionHeader : public QToolButton {
public:
  using QToolButton::QToolButton;

protected:
  void paintEvent(QPaintEvent *event) override {
    if (!isRightToLeft())
      return QToolButton::paintEvent(event);
    QStylePainter painter(this);
    QStyleOptionToolButton option;
    initStyleOption(&option);
    option.features &= ~QStyleOptionToolButton::Arrow;
    QPixmap room(option.iconSize);
    room.fill(Qt::transparent);
    option.icon = room;
    painter.drawComplexControl(QStyle::CC_ToolButton, option);
    QStyleOption arrow;
    arrow.initFrom(this);
    const int side = option.iconSize.height();
    arrow.rect = QRect(width() - side - 6, (height() - side) / 2, side, side);
    painter.drawPrimitive(arrowType() == Qt::DownArrow
                              ? QStyle::PE_IndicatorArrowDown
                              : QStyle::PE_IndicatorArrowLeft,
                          arrow);
  }
};
} // namespace

SettingsWidget::SettingsWidget(QWidget *parent, int screenNumber,
                               QString engineCachePath,
                               QString enginePersistentStoragePath)
    : QWidget(parent), ui(new Ui::SettingsWidget) {
  ui->setupUi(this);
  // Before a single string is set from code: everything on the page is still the
  // form's own text, which is the only moment the English behind a translation
  // can be read back (see harvestEnglishText).
  harvestEnglishText();
  nameControls(); // while the boxes still have their titles

  // Which build this is, under the window's own title, where someone who wants
  // it knows to look and nobody else has to see it. This is the one place it is
  // written out: a window with messages in it says nothing about builds, and
  // almost nobody reading messages has ever wanted to know.
  ui->buildLabel->setText(Utils::versionLabel());
  Utils::makeWatermark(ui->buildLabel);

#ifdef Q_OS_WIN
  // The Qt "widget style" chooser is a Linux desktop-theming nicety; on Windows
  // the native style is expected, so the control is hidden there.
  ui->label_8->hide();
  ui->styleComboBox->hide();
#endif

  this->engineCachePath = engineCachePath;
  this->enginePersistentStoragePath = enginePersistentStoragePath;

  ui->zoomFactorSpinBox->setRange(0.25, 5.0);
  ui->zoomFactorSpinBox->setValue(SettingsManager::instance()
                                      .settings()
                                      .value("zoomFactor", 1.0)
                                      .toDouble());

  ui->zoomFactorSpinBoxMaximized->setRange(0.25, 5.0);
  ui->zoomFactorSpinBoxMaximized->setValue(
      SettingsManager::instance()
          .settings()
          .value("zoomFactorMaximized", defaultZoomFactorMaximized)
          .toDouble());

  ui->closeButtonActionComboBox->setCurrentIndex(
      SettingsManager::instance()
          .settings()
          .value("closeButtonActionCombo", 0)
          .toInt());
  ui->notificationCheckBox->setChecked(
      SettingsManager::instance()
          .settings()
          .value("disableNotificationPopups", false)
          .toBool());
  ui->muteAudioCheckBox->setChecked(SettingsManager::instance()
                                        .settings()
                                        .value("muteAudio", false)
                                        .toBool());
  ui->autoPlayMediaCheckBox->setChecked(SettingsManager::instance()
                                            .settings()
                                            .value("autoPlayMedia", false)
                                            .toBool());
  // By index, never by text: the items are translated, and keying the stored
  // theme on what they happen to say in the current language is what used to
  // write windowTheme=claro and leave the app permanently unable to go dark.
  ui->themeComboBox->setCurrentIndex(themeIndexFromSettings());

  ui->userAgentLineEdit->setText(SettingsManager::instance()
                                     .settings()
                                     .value("useragent", defaultUserAgentStr)
                                     .toString());
  ui->userAgentLineEdit->home(true);
  ui->userAgentLineEdit->deselect();

  ui->notificationTimeOutspinBox->setValue(
      SettingsManager::instance()
          .settings()
          .value("notificationTimeOut", 9000)
          .toInt() /
      1000);
  ui->notificationCombo->setCurrentIndex(SettingsManager::instance()
                                             .settings()
                                             .value("notificationCombo", 0)
                                             .toInt());
  ui->notificationSoundCheckBox->setChecked(SettingsManager::instance()
                                                .settings()
                                                .value("notificationSound", true)
                                                .toBool());
  ui->useNativeFileDialog->setChecked(SettingsManager::instance()
                                          .settings()
                                          .value("useNativeFileDialog", true)
                                          .toBool());
  // Loading must not run the tray mutual-exclusion in the toggled slots, which
  // would rewrite the saved values in load order rather than by user intent.
  ui->startMinimized->blockSignals(true);
  ui->startMinimized->setChecked(SettingsManager::instance()
                                     .settings()
                                     .value("startMinimized", false)
                                     .toBool());
  ui->startMinimized->blockSignals(false);
  ui->rememberWindowLayoutCheckBox->setChecked(
      SettingsManager::instance()
          .settings()
          .value("rememberWindowLayout", false)
          .toBool());
  ui->unreadCountMutedCheckBox->setChecked(MainWindow::unreadCountIncludesMuted());
  ui->unreadCountArchivedCheckBox->setChecked(
      MainWindow::unreadCountIncludesArchived());
  ui->unreadCountMessagesCheckBox->setChecked(
      MainWindow::unreadCountCountsMessages());
  // Each one changes what a number on screen means, so the number is worked out
  // again at once rather than at the next message to arrive anywhere.
  const auto recount = [this]() {
    if (auto *w = qobject_cast<MainWindow *>(this->parent()))
      w->countUnreadEverywhere();
  };
  connect(ui->unreadCountMutedCheckBox, &QCheckBox::toggled, this,
          [recount](bool on) {
            MainWindow::setUnreadCountIncludesMuted(on);
            recount();
          });
  connect(ui->unreadCountArchivedCheckBox, &QCheckBox::toggled, this,
          [recount](bool on) {
            MainWindow::setUnreadCountIncludesArchived(on);
            recount();
          });
  connect(ui->unreadCountMessagesCheckBox, &QCheckBox::toggled, this,
          [recount](bool on) {
            MainWindow::setUnreadCountCountsMessages(on);
            recount();
          });
  ui->dismissEmojiPanelCheckBox->setChecked(
      SettingsManager::instance()
          .settings()
          .value("webtweaks/dismissExpressionsPanel", false)
          .toBool());
  ui->themeToggleButtonCheckBox->setChecked(
      SettingsManager::instance()
          .settings()
          .value("webtweaks/themeToggleButton", true)
          .toBool());
  ui->privacyBlurButtonCheckBox->setChecked(
      SettingsManager::instance()
          .settings()
          .value("webtweaks/privacyBlurButton", true)
          .toBool());
  ui->zoomButtonsCheckBox->setChecked(
      SettingsManager::instance()
          .settings()
          .value("webtweaks/zoomButtons", true)
          .toBool());
  ui->chatListStripButtonCheckBox->setChecked(
      SettingsManager::instance()
          .settings()
          .value("webtweaks/chatListStripButton", true)
          .toBool());
  ui->identifyInLinkedDevicesCheckBox->setChecked(
      SettingsManager::instance()
          .settings()
          .value("identifyInLinkedDevices", true)
          .toBool());
  ui->linkedDeviceBrowserLineEdit->setText(
      SettingsManager::instance()
          .settings()
          .value("linkedDeviceBrowserName")
          .toString());
  populateLanguages();
  populateChatThemes();
  populatePrivacyBlur();
  populateChatListPreviewSize();
  populateFontFamilies();
  populateSpellCheck();
  updateCustomCssButtons();
  ui->smoothScrollingCheckBox->setChecked(
      SettingsManager::instance().settings().value("smoothScrolling", false).toBool());
  ui->monochromeTrayIconCheckBox->setChecked(
      SettingsManager::instance().settings().value("monochromeTrayIcon", false).toBool());
  ui->monochromeBadgeRedCheckBox->setChecked(
      SettingsManager::instance().settings().value("monochromeBadgeRed", false).toBool());
  ui->hideTrayIconCheckBox->blockSignals(true);
  ui->hideTrayIconCheckBox->setChecked(
      SettingsManager::instance().settings().value("hideTrayIcon", false).toBool());
  ui->hideTrayIconCheckBox->blockSignals(false);
  ui->hideMutedStatusCheckBox->setChecked(MutedStatus::isEnabled());
  ui->autoRestartCheckBox->setChecked(
      SettingsManager::instance().settings().value("autoRestartOnCrash", false).toBool());
  ui->interfaceFontSizeSpinBox->blockSignals(true);
  ui->interfaceFontSizeSpinBox->setValue(
      SettingsManager::instance()
          .settings()
          .value("interfaceFontSize", qApp->font().pointSize())
          .toInt());
  ui->interfaceFontSizeSpinBox->blockSignals(false);
  loadPerformanceSettings();
  loadNetworkSettings();
  loadNotificationRules();
  loadShortcuts();
  loadCloudApiSettings();
  loadLocalApiSettings();
  refreshJsAddonsList();
  refreshCannedList();
  ui->lockOnMinimizeCheckBox->setChecked(
      SettingsManager::instance().settings().value("lockOnHideToTray", false).toBool());
  ui->lockOnScreenLockCheckBox->blockSignals(true);
  ui->lockOnScreenLockCheckBox->setChecked(ScreenLock::isEnabled());
  ui->lockOnScreenLockCheckBox->blockSignals(false);
#ifndef Q_OS_LINUX
  ui->lockOnScreenLockCheckBox->setVisible(false);
#endif
  {
    const bool followSystem =
        SettingsManager::instance().settings().value("followSystemTheme", false).toBool();
    ui->followSystemThemeCheckBox->blockSignals(true);
    ui->followSystemThemeCheckBox->setChecked(followSystem);
    ui->followSystemThemeCheckBox->blockSignals(false);
    ui->themeComboBox->setEnabled(!followSystem);
    ui->automaticThemeCheckBox->setEnabled(!followSystem);
  }
  updateChatWallpaperButtons();

  this->appAutoLockingSetChecked(
      SettingsManager::instance()
          .settings()
          .value("appAutoLocking", defaultAppAutoLock)
          .toBool());

  ui->autoLockDurationSpinbox->setValue(
      SettingsManager::instance()
          .settings()
          .value("autoLockDuration", defaultAppAutoLockDuration)
          .toInt());
  ui->minimizeOnTrayIconClick->blockSignals(true);
  ui->minimizeOnTrayIconClick->setChecked(
      SettingsManager::instance()
          .settings()
          .value("minimizeOnTrayIconClick", false)
          .toBool());
  ui->minimizeOnTrayIconClick->blockSignals(false);
  ui->minimizeOnlyFocusedWindowCheckBox->blockSignals(true);
  ui->minimizeOnlyFocusedWindowCheckBox->setChecked(
      SettingsManager::instance()
          .settings()
          .value("minimizeOnlyFocusedWindow", false)
          .toBool());
  ui->minimizeOnlyFocusedWindowCheckBox->blockSignals(false);
  {
    const QSignalBlocker quiet(ui->downloadLayoutComboBox);
    ui->downloadLayoutComboBox->setCurrentIndex(int(DownloadFolders::layout()));
  }
  ui->defaultDownloadLocation->setText(QDir::toNativeSeparators(
      SettingsManager::instance()
          .settings()
          .value("defaultDownloadLocation",
                 QStandardPaths::writableLocation(
                     QStandardPaths::DownloadLocation) +
                     QLatin1Char('/') + QApplication::applicationDisplayName())
          .toString()));

  ui->styleComboBox->blockSignals(true);
  ui->styleComboBox->addItems(QStyleFactory::keys());
  ui->styleComboBox->blockSignals(false);
  ui->styleComboBox->setCurrentText(SettingsManager::instance()
                                        .settings()
                                        .value("widgetStyle", "Fusion")
                                        .toString());

  ui->automaticThemeCheckBox->blockSignals(true);
  bool automaticThemeSwitching = SettingsManager::instance()
                                     .settings()
                                     .value("automaticTheme", false)
                                     .toBool();
  ui->automaticThemeCheckBox->setChecked(automaticThemeSwitching);
  ui->automaticThemeCheckBox->blockSignals(false);

  themeSwitchTimer = new QTimer(this);
  themeSwitchTimer->setInterval(60000); // 1 min
  connect(themeSwitchTimer, &QTimer::timeout, this,
          [=]() { themeSwitchTimerTimeout(); });

  // instantly call the timeout slot if automatic theme switching enabled
  if (automaticThemeSwitching)
    themeSwitchTimerTimeout();
  // start regular timer to update theme
  updateAutomaticTheme();

  // The passcode is stored hashed (issue #42) and must never be shown; the
  // viewer only reflects whether one is set.
  this->setCurrentPasswordText(
      SettingsManager::instance().settings().value("asdfg").isValid()
          ? QString()
          : QStringLiteral("Require setup"));

  applyThemeQuirks();

  ui->setUserAgent->setEnabled(false);

  // event filter to prevent wheel event on certain widgets
  foreach (QSlider *slider, this->findChildren<QSlider *>()) {
    slider->installEventFilter(this);
  }
  foreach (QComboBox *box, this->findChildren<QComboBox *>()) {
    box->installEventFilter(this);
  }
  // QAbstractSpinBox, not QSpinBox: the interface scale and the two zoom factors
  // are QDoubleSpinBox, which is a sibling of QSpinBox and not a subclass of it —
  // so those three were left out of this guard and a wheel scrolling the page went
  // on changing them under the pointer. The interface scale is the one that hurts:
  // it only takes effect at the next launch, so the app comes back at half size
  // with nothing to connect it to.
  foreach (QAbstractSpinBox *spinBox, this->findChildren<QAbstractSpinBox *>()) {
    spinBox->installEventFilter(this);
  }
  // The lists inside the page scroll themselves and keep the wheel that starts
  // on them, but a page scroll passing over one must not stop dead there — which
  // is what happens when Qt hands them the event directly.
  foreach (QAbstractScrollArea *area,
           this->findChildren<QAbstractScrollArea *>()) {
    if (area != ui->scrollArea)
      area->viewport()->installEventFilter(this);
  }

  ui->scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  this->setMinimumHeight(580);

  ui->scrollArea->setMinimumWidth(
      ui->groupBox_8->sizeHint().width() + ui->scrollArea->sizeHint().width() +
      ui->scrollAreaWidgetContents->layout()->spacing());
  if (SettingsManager::instance().settings().value("settingsGeo").isValid()) {
    this->restoreGeometry(SettingsManager::instance()
                              .settings()
                              .value("settingsGeo")
                              .toByteArray());
    QRect screenRect = QGuiApplication::screens().at(screenNumber)->geometry();
    if (!screenRect.contains(this->pos())) {
      this->move(screenRect.center() - this->rect().center());
    }
  }

  // ── Re-section "General settings" + collapsible accordion ───────────────────
  // The single "General settings" group had grown overwhelming, so its controls
  // are redistributed into themed sub-sections. Every sub-section — and each
  // pre-existing group below it — becomes a collapsible row with an arrow header
  // (▸ collapsed / ▾ open); toggling hides/shows the WHOLE group as one widget,
  // so a collapsed section shrinks to just its header instead of an empty box.
  // Only the first row is open on launch.
  if (auto *outer =
          qobject_cast<QVBoxLayout *>(ui->scrollAreaWidgetContents->layout())) {
    QWidget *host = ui->scrollAreaWidgetContents;

    // An empty titled sub-section, ready to receive controls.
    int sectionCount = 0;
    const auto newSection = [host, &sectionCount](const QString &title) {
      auto *g = new QGroupBox(title, host);
      // Named so makeCollapsible can draw its outline by object name; a bare
      // "QGroupBox" rule would reach the nested groups inside it too. The name
      // must be a plain ASCII identifier: it goes into a Qt style-sheet selector
      // (QGroupBox#name), whose parser rejects the accents and slashes a
      // translated title can carry ("Básico", "IA/traducción") — which is why it
      // is an index, not the title.
      g->setObjectName(
          QStringLiteral("whatlySection%1").arg(sectionCount++));
      auto *v = new QVBoxLayout(g);
      v->setContentsMargins(12, 6, 6, 6);
      v->setSpacing(6);
      return g;
    };
    const auto body = [](QGroupBox *g) {
      return qobject_cast<QVBoxLayout *>(g->layout());
    };
    // Move a whole nested layout, detaching it from its current parent layout.
    const auto moveLayout = [](QVBoxLayout *dst, QLayout *inner) {
      if (!dst || !inner)
        return;
      if (auto *p = qobject_cast<QLayout *>(inner->parent()))
        p->removeItem(inner);
      dst->addLayout(inner);
    };
    // Move one control (detached from its source layout) onto its own row. An
    // `end` widget rides at the right-hand end of that row instead of costing a
    // row of its own — the shape the zoom controls already use.
    const auto moveWidget = [](QVBoxLayout *dst, QWidget *w, QLayout *src,
                               QWidget *end = nullptr) {
      if (!dst || !w)
        return;
      if (src)
        src->removeWidget(w);
      if (!end) {
        dst->addWidget(w);
        return;
      }
      auto *h = new QHBoxLayout;
      h->setContentsMargins(0, 0, 0, 0);
      h->addWidget(w);
      h->addStretch(1);
      h->addWidget(end);
      dst->addLayout(h);
    };
    // Move a label + field pair onto a single row.
    const auto moveRow = [](QVBoxLayout *dst, QWidget *a, QWidget *b,
                            QLayout *src, QWidget *end = nullptr) {
      if (!dst)
        return;
      auto *h = new QHBoxLayout;
      h->setContentsMargins(0, 0, 0, 0);
      if (a) {
        if (src)
          src->removeWidget(a);
        h->addWidget(a);
      }
      if (b) {
        if (src)
          src->removeWidget(b);
        h->addWidget(b, 1);
      }
      if (end)
        h->addWidget(end);
      dst->addLayout(h);
    };
    // A second "Restart now", for a section that has one setting needing a
    // restart rather than a run of them. Same words and same tooltip as the
    // button in the .ui, so there is nothing extra to translate.
    const auto restartButton = [this]() {
      auto *b = new QPushButton(ui->restartNowButton->text(), this);
      b->setToolTip(ui->restartNowButton->toolTip());
      b->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
      connect(b, &QPushButton::clicked, this,
              &SettingsWidget::restartRequested);
      return b;
    };
    // Move a label + a nested control-layout pair onto a single row.
    const auto moveRowL = [](QVBoxLayout *dst, QWidget *a, QLayout *sub,
                             QLayout *srcOfA) {
      if (!dst)
        return;
      auto *h = new QHBoxLayout;
      h->setContentsMargins(0, 0, 0, 0);
      if (a) {
        if (srcOfA)
          srcOfA->removeWidget(a);
        h->addWidget(a);
      }
      if (sub) {
        if (auto *p = qobject_cast<QLayout *>(sub->parent()))
          p->removeItem(sub);
        h->addLayout(sub, 1);
      }
      dst->addLayout(h);
    };

    QLayout *G = ui->gridLayout;    // the old loose grab-bag grid
    QLayout *G6 = ui->gridLayout_6; // close-button / shortcuts / permissions

    // ── Basics ──────────────────────────────────────────────
    auto *basics = newSection(tr("Basics"));
    moveRow(body(basics), ui->languageLabel, ui->languageComboBox, G,
            restartButton());
    m_languageNote = new QLabel(this);
    m_languageNote->setObjectName(QStringLiteral("languageNote"));
    m_languageNote->setWordWrap(true);
    m_languageNote->setOpenExternalLinks(true);
    body(basics)->addWidget(m_languageNote);
    connect(ui->languageComboBox, &QComboBox::currentIndexChanged, this,
            &SettingsWidget::updateLanguageNote);
    updateLanguageNote();
    moveLayout(body(basics), ui->gridLayout_7); // default download location
    moveWidget(body(basics), ui->useNativeFileDialog, G);
    moveWidget(body(basics), ui->identifyInLinkedDevicesCheckBox, G);
    moveLayout(body(basics), ui->linkedDeviceBrowserLayout);

    // ── Appearance ──────────────────────────────────────────
    auto *appearance = newSection(tr("Appearance"));
    moveLayout(body(appearance), ui->gridLayout_5);     // display theme block
    moveLayout(body(appearance), ui->horizontalLayout); // widget style (Linux)
    moveRow(body(appearance), ui->chatThemeLabel, ui->chatThemeComboBox, G);
    moveRowL(body(appearance), ui->chatWallpaperLabel, ui->chatWallpaperLayout,
             G);
    moveRow(body(appearance), ui->fontFamilyLabel, ui->fontFamilyComboBox, G);
    moveRow(body(appearance), ui->interfaceFontSizeLabel,
            ui->interfaceFontSizeSpinBox, G);
    moveRowL(body(appearance), ui->customCssLabel, ui->customCssLayout, G);
    moveWidget(body(appearance), ui->themeToggleButtonCheckBox, G);
    moveWidget(body(appearance), ui->zoomButtonsCheckBox, G);
    moveWidget(body(appearance), ui->chatListStripButtonCheckBox, G);
    auto addSidebarToggle = [this, appearance, &body](const QString &label,
                                                      const char *key) {
      auto *cb = new QCheckBox(label, this);
      cb->setChecked(SettingsManager::instance()
                         .settings()
                         .value(QLatin1String(key), false)
                         .toBool());
      connect(cb, &QCheckBox::toggled, this, [this, key](bool checked) {
        QSettings &s = SettingsManager::instance().settings();
        s.setValue(QLatin1String(key), checked);
        s.sync();
        emit webTweaksChanged();
      });
      body(appearance)->addWidget(cb);
    };
    addSidebarToggle(tr("Hide Status in sidebar"),
                     "webtweaks/hideSidebarStatus");
    addSidebarToggle(tr("Hide Channels in sidebar"),
                     "webtweaks/hideSidebarChannels");
    addSidebarToggle(tr("Hide Communities in sidebar"),
                     "webtweaks/hideSidebarCommunities");
    addSidebarToggle(tr("Hide Meta AI in sidebar"),
                     "webtweaks/hideSidebarMetaAI");
    moveRow(body(appearance), ui->chatListPreviewSizeLabel,
            ui->chatListPreviewSizeComboBox, G);
    moveWidget(body(appearance), ui->smoothScrollingCheckBox, G);
    moveWidget(body(appearance), ui->monochromeTrayIconCheckBox, G);
    moveWidget(body(appearance), ui->monochromeBadgeRedCheckBox, G);

    // ── Notifications ───────────────────────────────────────
    auto *notifications = newSection(tr("Notifications"));
    moveLayout(body(notifications), ui->gridLayout_8); // whole notice block

    // ── Chatting ────────────────────────────────────────────
    auto *chatting = newSection(tr("Chatting"));
    moveRow(body(chatting), ui->spellCheckCheckBox,
            ui->spellCheckLanguageComboBox, G);
    moveWidget(body(chatting), ui->muteAudioCheckBox, G);
    moveWidget(body(chatting), ui->autoPlayMediaCheckBox, G);
    moveWidget(body(chatting), ui->dismissEmojiPanelCheckBox, G);
    moveWidget(body(chatting), ui->unreadCountMutedCheckBox, G);
    moveWidget(body(chatting), ui->unreadCountArchivedCheckBox, G);
    moveWidget(body(chatting), ui->unreadCountMessagesCheckBox, G);
    moveWidget(body(chatting), ui->hideMutedStatusCheckBox, G);
    // Two everyday messaging preferences that were filed under "Performance &
    // Privacy", where nobody would think to look for them: how photos are sent,
    // and whether Enter holds a message briefly before it goes. Neither has
    // anything to do with performance.
    moveWidget(body(chatting), ui->hdMediaCheckBox,
               ui->verticalLayoutPerformance);
    moveLayout(body(chatting), ui->horizontalLayoutUndoSend);

    // ── Spell-check dictionaries ─────────────────────────────
    // The full set is ~43 MB, so packages bundle a minimum and the rest are
    // fetched on demand (issue #46). The list that does it is the language picker
    // in "Chatting" above: every language gets a row there, and the row carries
    // the one control its state allows — a tick box and a bin for one you have, a
    // download arrow for one you have not.
    if (!m_dictManager)
      m_dictManager = new DictionaryManager(this);
    connect(m_dictManager, &DictionaryManager::catalogReady, this,
            [this](const QList<DictionaryEntry> &entries) {
              m_dictCatalog = entries;
              m_dictCatalogError.clear();
              m_dictCatalogTries = 0;
              populateSpellCheck(); // offer the downloadable languages in the picker

              // One-time: if nothing is chosen yet and the system locale's
              // dictionary is downloadable but not installed, fetch it so the
              // user's own language works out of the box (issue #46).
              auto &s = SettingsManager::instance().settings();
              if (s.value(QStringLiteral("dictLocaleFetched"), false).toBool())
                return;
              s.setValue(QStringLiteral("dictLocaleFetched"), true);
              if (!s.value(QStringLiteral("spellCheckLanguages"))
                       .toStringList()
                       .isEmpty())
                return;
              const QStringList have = Dictionaries::availableDictionaries();
              const QString loc = QLocale::system().name();
              const QString lang = loc.section(QLatin1Char('_'), 0, 0);
              for (const DictionaryEntry &e : m_dictCatalog) {
                if (have.contains(e.code))
                  continue;
                if (e.code == loc || e.code == lang ||
                    e.code.startsWith(lang + QLatin1Char('_'))) {
                  m_dictManager->download(e);
                  break;
                }
              }
            });

    // The list of downloadable languages comes from a GitHub release, and a fetch
    // of it fails from time to time for reasons that have nothing to do with the
    // user — an HTTP/2 stream refused on the way through the redirect is the one
    // seen in practice. Try again twice before believing it, and then say so on a
    // row instead of showing a list of the two installed languages as if that were
    // all there is.
    connect(m_dictManager, &DictionaryManager::catalogFailed, this,
            [this](const QString &error) {
              qWarning() << "whatly: could not fetch the dictionary catalogue:"
                         << error;
              m_dictCatalogError = error;
              if (m_dictCatalogTries < 3) {
                QTimer::singleShot(m_dictCatalogTries * 2000 - 1000, this,
                                   [this] { fetchDictionaryCatalog(); });
                return;
              }
              populateSpellCheck();
            });

    // A download in flight shows its per-cent on its own row, so the list is also
    // where you watch it arrive.
    connect(m_dictManager, &DictionaryManager::downloadProgress, this,
            [this](const QString &code, int percent) {
              setSpellCheckRowProgress(code, percent);
            });
    connect(m_dictManager, &DictionaryManager::downloadFinished, this,
            [this](const QString &code, bool ok, const QString &error) {
              if (!ok) {
                setSpellCheckRowProgress(code, DictionaryRows::Failed, error);
                return;
              }
              // A language you went and fetched is one you mean to write in, so it
              // arrives ticked; re-reading the list hands it to Chromium, which is
              // what makes it work without a restart.
              QStringList chosen = SettingsManager::instance()
                                       .settings()
                                       .value(QStringLiteral("spellCheckLanguages"))
                                       .toStringList();
              if (!chosen.contains(code)) {
                chosen << code;
                SettingsManager::instance().settings().setValue(
                    QStringLiteral("spellCheckLanguages"), chosen);
              }
              populateSpellCheck();
              emit spellCheckChanged();
            });
    fetchDictionaryCatalog(); // the downloadable languages, for the picker

    // ── Privacy & Lock ──────────────────────────────────────
    auto *privacy = newSection(tr("Privacy & Lock"));
    moveRow(body(privacy), ui->privacyBlurLabel, ui->privacyBlurComboBox, G);
    moveWidget(body(privacy), ui->privacyBlurButtonCheckBox, G);
    moveLayout(body(privacy), ui->gridLayout_3); // app-lock block
    // The two genuinely privacy settings out of the old "Performance & Privacy"
    // group — which is what the "& Privacy" in its name was promising. Focus mode
    // hides chat-list previews from anyone looking at the screen, and the WebRTC
    // shield stops calls leaking the local address.
    moveWidget(body(privacy), ui->focusModeCheckBox,
               ui->verticalLayoutPerformance);
    moveWidget(body(privacy), ui->webrtcShieldCheckBox,
               ui->verticalLayoutPerformance);
    moveWidget(body(privacy), ui->cleanLinksCheckBox,
               ui->verticalLayoutPerformance);
    moveWidget(body(privacy), ui->secretStoreLabel, ui->verticalLayoutPerformance);

    // ── Window & zoom ───────────────────────────────────────
    auto *window = newSection(tr("Window && zoom"));
    moveRow(body(window), ui->label, ui->closeButtonActionComboBox, G6);
    moveWidget(body(window), ui->startMinimized, G);
    moveWidget(body(window), ui->minimizeOnTrayIconClick, G);
    moveWidget(body(window), ui->rememberWindowLayoutCheckBox, G);
    moveWidget(body(window), ui->hideTrayIconCheckBox, G);
    // These settings shape the window's own chrome, so they belong here rather
    // than under "Network & Startup", where the frame checkbox had ended up
    // next to the autostart one and was not where anyone looked for it. The
    // frame checkbox keeps the Restart-now button beside it (#27).
    moveWidget(body(window), ui->alwaysShowAccountTabsCheckBox, G);
    moveWidget(body(window), ui->customWindowFrameCheckBox, G,
               ui->restartNowButton);
    moveWidget(body(window), ui->tabsInTitleBarCheckBox, G);
    moveLayout(body(window), ui->gridLayout_9); // zoom block
    // Interface scale belongs beside the zoom controls, not under "Network &
    // Startup" where it sat next to the autostart checkbox — the same mistake the
    // frame checkbox made, and this section already carries the Restart-now
    // button its label asks for.
    moveLayout(body(window), ui->horizontalLayoutScale);
    // Last in the section: it qualifies how the windows this section configures
    // are put away, rather than being one more of the tray checkboxes above.
    moveWidget(body(window), ui->minimizeOnlyFocusedWindowCheckBox, G);

    // ── AI & translation ────────────────────────────────────
    // The largest thing in the old "Performance & Privacy" group by far: two
    // whole feature panels, each with an endpoint, a model or target language and
    // an API key. They are neither performance nor privacy, and burying them
    // there is most of why that group was impossible to navigate.
    auto *aiTranslation = newSection(tr("AI && translation"));
    moveWidget(body(aiTranslation), ui->aiGroupBox,
               ui->verticalLayoutPerformance);
    moveWidget(body(aiTranslation), ui->translationGroupBox,
               ui->verticalLayoutPerformance);

    auto *speech = new SpeechSettings(this);
    connect(speech, &SpeechSettings::changed, this,
            &SettingsWidget::transcriptionChanged);
    body(aiTranslation)->addWidget(speech);

    // ── Advanced ────────────────────────────────────────────
    auto *advanced = newSection(tr("Advanced"));
    moveLayout(body(advanced), ui->horizontalLayout_3); // user agent
    moveWidget(body(advanced), ui->autoRestartCheckBox, G);
    moveRow(body(advanced), ui->label_9, ui->showShortcutsButton, G6);
    moveRow(body(advanced), ui->label_10, ui->showPermissionsButton, G6);
    moveRow(body(advanced), ui->mediaTestLabel, ui->mediaTestButton, G6);

    // The emptied "General settings" shell (and its leftover separator lines)
    // are no longer needed; the arrow headers separate the sections now.
    outer->removeWidget(ui->groupBox_8);
    delete ui->groupBox_8;

    // Place the everyday sub-sections above the pre-existing groups, in reading
    // order; "Advanced" is pushed to the very bottom of the whole list.
    outer->insertWidget(0, basics);
    outer->insertWidget(1, appearance);
    outer->insertWidget(2, notifications);
    outer->insertWidget(3, chatting);
    outer->insertWidget(4, aiTranslation);
    outer->insertWidget(5, privacy);
    outer->insertWidget(6, window);
    outer->addWidget(advanced);

    QScrollArea *scrollArea = ui->scrollArea;
    const auto makeCollapsible = [outer, scrollArea](QGroupBox *box,
                                                     bool open) {
      if (!box)
        return;
      const int idx = outer->indexOf(box);
      if (idx < 0)
        return;
      delete outer->takeAt(idx); // detach the bare group from the column

      auto *section = new QWidget(box->parentWidget());
      auto *sv = new QVBoxLayout(section);
      sv->setContentsMargins(0, 0, 0, 0);
      sv->setSpacing(0);

      auto *header = new SectionHeader(section);
      // An ampersand on its own would be taken for a keyboard shortcut.
      static const QRegularExpression lone(QStringLiteral("(?<!&)&(?=\\s)"));
      header->setText(box->title().replace(lone, QStringLiteral("&&")));
      header->setCheckable(true);
      header->setChecked(open);
      header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
      const auto closed =
          header->isRightToLeft() ? Qt::LeftArrow : Qt::RightArrow;
      header->setArrowType(open ? Qt::DownArrow : closed);
      header->setAutoRaise(true);
      header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
      header->setStyleSheet("QToolButton { border: none; font-weight: bold; "
                            "text-align: left; padding: 3px 6px; }");

      box->setTitle(QString()); // the header shows the title now
      // An outline around an open section's contents, so it reads as one block
      // belonging to the header above it rather than as loose controls. Scoped
      // by object name: a plain "QGroupBox" rule would also outline the groups
      // nested inside, doubling the borders.
      box->setStyleSheet(
          QStringLiteral("QGroupBox#%1{border:1px solid palette(mid);"
                         "border-radius:6px;margin-top:0px;padding:2px}")
              .arg(box->objectName()));
      box->setVisible(open);

      QObject::connect(
          header, &QToolButton::toggled, box,
          [box, header, section, scrollArea, closed](bool on) {
            box->setVisible(on);
            header->setArrowType(on ? Qt::DownArrow : closed);
            if (!on || !scrollArea)
              return;
            // Newly revealed content may extend past the bottom of the window;
            // nudge the view down just enough to bring this section's last item
            // back on screen (never scrolls up).
            QTimer::singleShot(0, scrollArea, [scrollArea, section]() {
              QWidget *content = scrollArea->widget();
              if (!content)
                return;
              if (QLayout *l = content->layout())
                l->activate(); // settle geometry before measuring
              const int sectionBottom =
                  section->mapTo(content, QPoint(0, section->height())).y();
              QScrollBar *vsb = scrollArea->verticalScrollBar();
              const int need = sectionBottom - scrollArea->viewport()->height();
              if (need <= vsb->value())
                return;
              // Ease the scroll over ~1.5 s (reusing one animation per scrollbar
              // so rapid toggles don't fight) so the jump is easy to follow
              // rather than an instant snap.
              auto *anim = vsb->findChild<QPropertyAnimation *>();
              if (!anim) {
                anim = new QPropertyAnimation(vsb, "value", vsb);
                anim->setEasingCurve(QEasingCurve::InOutCubic);
              }
              anim->stop();
              anim->setDuration(1500);
              anim->setStartValue(vsb->value());
              anim->setEndValue(qMin(need, vsb->maximum()));
              anim->start();
            });
          });

      sv->addWidget(header);
      sv->addWidget(box); // reparents the group into the section
      outer->insertWidget(idx, section);
    };

    makeCollapsible(basics, true); // open on launch
    makeCollapsible(appearance, false);
    makeCollapsible(notifications, false);
    makeCollapsible(chatting, false);
    makeCollapsible(aiTranslation, false);
    makeCollapsible(privacy, false);
    makeCollapsible(window, false);
    makeCollapsible(advanced, false);
    // Give each group made up entirely of restart-only settings its own
    // "Restart now" button (bottom-right) — the same one offered beside
    // Interface language and the window-frame controls (#27). One per group.
    const auto addGroupRestart = [restartButton](QVBoxLayout *v) {
      if (!v)
        return;
      auto *h = new QHBoxLayout;
      h->setContentsMargins(0, 0, 0, 0);
      h->addStretch(1);
      h->addWidget(restartButton());
      v->addLayout(h);
    };
    // Opt-in diagnostics: a switch that turns on a scroll-timing probe and a
    // button that copies what it has gathered, for pasting into a bug report.
    // Off by default and injected only while on, so it costs nothing otherwise.
    if (ui->verticalLayoutPerformance) {
      auto *diag = new QCheckBox(tr("Collect performance diagnostics"), this);
      diag->setToolTip(
          tr("Measures how smoothly chats scroll and how long keys take to "
             "show, to attach to a bug report. Only times are recorded, never "
             "what you type. Off by default."));
      diag->setChecked(Diagnostics::scrollProbeEnabled());
      connect(diag, &QCheckBox::toggled, this, [this](bool on) {
        Diagnostics::setScrollProbeEnabled(on);
        emit diagnosticsChanged();
      });
      ui->verticalLayoutPerformance->addWidget(diag);

      auto *copyDiag = new QPushButton(tr("Copy diagnostics"), this);
      copyDiag->setToolTip(
          tr("Copy the collected figures to the clipboard (and the log) so they "
             "can be pasted into a bug report."));
      copyDiag->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
      connect(copyDiag, &QPushButton::clicked, this,
              &SettingsWidget::copyDiagnosticsRequested);
      auto *diagRow = new QHBoxLayout;
      diagRow->setContentsMargins(0, 0, 0, 0);
      diagRow->addStretch(1);
      diagRow->addWidget(copyDiag);
      ui->verticalLayoutPerformance->addLayout(diagRow);
    }
    addGroupRestart(ui->verticalLayoutPerformance);
    addGroupRestart(ui->verticalLayoutJsAddons);
    addGroupRestart(ui->verticalLayoutShortcuts);

    makeCollapsible(ui->groupBox_7, false);          // Storage
    makeCollapsible(ui->groupBoxPerformance, false); // Performance
    makeCollapsible(ui->groupBoxNetwork, false);     // Network & Startup
    makeCollapsible(ui->groupBoxJsAddons, false);    // JS Addons
    makeCollapsible(ui->groupBoxCanned, false);      // Canned responses
    makeCollapsible(ui->groupBoxShortcuts, false);   // Shortcuts
    // These two arrived after the redesign and were left as bare groups, so
    // they were the only settings on the page with no header to fold them away.
    //
    // PLEASE KEEP IT THAT WAY: every setting on this page lives inside a
    // section that folds. A new one goes into whichever section above it
    // belongs to; a new group of them gets a header of its own and joins this
    // list. Nothing should sit loose on the page — that is how the custom
    // window frame ended up somewhere nobody looked for it.
    makeCollapsible(ui->groupBoxCloudApi, false);    // Cloud API
    makeCollapsible(ui->groupBoxLocalApi, false);    // Local API & webhooks

    // Stack the section headers directly beneath one another with about one
    // character of breathing room, instead of letting the column stretch them
    // apart to fill the window height.
    outer->setSpacing(this->fontMetrics().averageCharWidth());
    outer->addStretch(1);
  }

  // Last, because it filters what the block above has just finished building
  // (issue #39). The index itself waits for the first keystroke: on a page this
  // size it is a walk of a few hundred widgets, and most visits never search.
  buildSearchBox();

  Accessibility::orderByLayout(this);
}

bool SettingsWidget::eventFilter(QObject *obj, QEvent *event) {

  // The spell-check combo has to be editable to show a summary of what is ticked
  // rather than one entry's text — and an editable combo opens its list only when
  // the arrow is clicked, so clicking the box itself did nothing whatsoever. Open
  // it from anywhere on the box, the way every other combo on this page behaves.
  if (event->type() == QEvent::MouseButtonPress &&
      ui->spellCheckLanguageComboBox->lineEdit() &&
      obj == ui->spellCheckLanguageComboBox->lineEdit()) {
    auto *combo = ui->spellCheckLanguageComboBox;
    // Hand the click to the arrow rather than calling showPopup() ourselves.
    //
    // showPopup() alone made the list flash and vanish: it appears under the
    // pointer and the release that follows lands on it, which a popup shown this
    // instant reads as a click outside itself. Qt's own arrow path is the only one
    // that swallows that release — QComboBox::mousePressEvent starts the container's
    // block-release timer, and nothing public starts it — and deferring the call
    // past the release did not help either, because the list is then shown with the
    // combo still unfocused and closes on the activation change instead. Which is
    // why clicking the arrow once cured it for the rest of the session, and why the
    // fix is to take that same path every time.
    QStyleOptionComboBox opt;
    opt.initFrom(combo);
    const QPoint arrow =
        combo->style()
            ->subControlRect(QStyle::CC_ComboBox, &opt,
                             QStyle::SC_ComboBoxArrow, combo)
            .center();
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(arrow),
                      QPointF(combo->mapToGlobal(arrow)), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(combo, &press);
    return true;
  }

  // The spell-check language list is a multi-select and a dictionary manager: a
  // click on a row toggles that language's tick and keeps the list open (instead of
  // picking one entry and closing, which is what a plain combo does), and a click
  // on the row's button downloads or deletes that language's dictionary.
  if (ui->spellCheckLanguageComboBox->view() &&
      obj == ui->spellCheckLanguageComboBox->view()->viewport() &&
      (event->type() == QEvent::MouseButtonRelease ||
       event->type() == QEvent::MouseMove)) {
    QAbstractItemView *view = ui->spellCheckLanguageComboBox->view();
    if (event->type() == QEvent::MouseMove) {
      // The button lights up under the pointer, and moving within one row is a
      // move the view would not repaint for on its own.
      view->viewport()->update();
      return QWidget::eventFilter(obj, event);
    }
    auto *me = static_cast<QMouseEvent *>(event);
    const QModelIndex index = view->indexAt(me->pos());
    if (index.isValid() && index.data(DictionaryRows::CodeRole).toString().isEmpty()) {
      // The row that says the list of downloadable languages could not be
      // fetched: it stands for no language, so clicking it anywhere retries.
      m_spellRowsSyncing = true;
      view->model()->setData(index, tr("Fetching the list of languages…"),
                             Qt::DisplayRole);
      m_spellRowsSyncing = false;
      m_dictCatalogTries = 0;
      fetchDictionaryCatalog();
      return true;
    }
    if (index.isValid()) {
      const auto action = static_cast<DictionaryRows::Action>(
          index.data(DictionaryRows::ActionRole).toInt());
      if (action != DictionaryRows::Action::None &&
          DictionaryRowDelegate::actionRect(view->visualRect(index),
                                            view->layoutDirection())
              .contains(me->pos())) {
        const QString code = index.data(DictionaryRows::CodeRole).toString();
        if (action == DictionaryRows::Action::Download)
          downloadDictionary(code);
        else
          deleteDictionary(code);
      } else if (index.data(DictionaryRows::InstalledRole).toBool()) {
        // Only a language that is here can be ticked; a row waiting to be
        // downloaded has nothing to check spelling with yet.
        const Qt::CheckState now =
            view->model()->data(index, Qt::CheckStateRole).value<Qt::CheckState>();
        view->model()->setData(index, now == Qt::Checked ? Qt::Unchecked
                                                          : Qt::Checked,
                               Qt::CheckStateRole);
      }
    }
    return true; // consume, so the popup does not close
  }

  // Sliders, combo boxes and spin boxes have this filter installed so the wheel
  // cannot change their value under a passing pointer. Swallowing the event did
  // that, but it also stopped the page: a scroll started anywhere died the moment
  // the pointer crossed one of them, so reaching the bottom of Settings meant
  // steering around every control on the way. Scroll the page by hand instead, so
  // the gesture stays with what it started on and the control still ignores it.
  //
  // Done by moving the scrollbar rather than re-sending the event: the viewport is
  // also a child of this widget, so forwarding would come straight back here.
  if (event->type() == QEvent::Wheel && isChildOf(this, obj)) {
    auto *wheel = static_cast<QWheelEvent *>(event);
    auto *target = qobject_cast<QWidget *>(obj);

    // An open drop-down list is a window of its own, floating above the page.
    // Scrolling the page under it left the list hanging in mid-air over settings
    // it has nothing to do with — the wheel over a list belongs to the list. The
    // spell-check picker reached this because its viewport carries this filter
    // for the multi-select clicks above.
    if (target && target->window() != this->window())
      return QWidget::eventFilter(obj, event);

    // A mouse wheel has no begin/end phase, so a gesture is however many notches
    // arrive without a pause, and whatever the first one chose keeps the rest of
    // them: a page scroll must not park itself the moment the pointer crosses a
    // list, and a list being scrolled must not hand the page a stray notch when
    // it reaches its end.
    if (!m_wheelIdle.isValid() || m_wheelIdle.hasExpired(400))
      m_wheelScrollsPage = !hasScrollOfItsOwn(target, wheel->angleDelta().y());
    m_wheelIdle.restart();
    if (!m_wheelScrollsPage)
      return QWidget::eventFilter(obj, event);

    QScrollBar *bar = ui->scrollArea ? ui->scrollArea->verticalScrollBar()
                                     : nullptr;
    const int dy = wheel->angleDelta().y();
    if (bar && dy != 0) {
      // Three steps per notch (a notch is 120), matching what the scroll area
      // does on its own, and keeping the division last so a high-resolution
      // wheel's smaller deltas are not rounded away to nothing.
      bar->setValue(bar->value() - dy * bar->singleStep() * 3 / 120);
    }
    return true;
  }
  return QWidget::eventFilter(obj, event);
}

void SettingsWidget::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  wrapLongTooltips();
}

void SettingsWidget::wrapLongTooltips() {
  // Two thirds of the window, with a floor so a very narrow Settings window does
  // not produce a one-word-per-line column.
  const int wrapAt = qMax(360, width() * 2 / 3);
  const auto widgets = findChildren<QWidget *>();
  for (QWidget *w : widgets) {
    // The original plain text is kept on the widget, so re-wrapping after a
    // resize starts from the source rather than from the previous wrapping.
    QVariant stored = w->property("whatlyPlainTip");
    QString plain = stored.isValid() ? stored.toString() : w->toolTip();
    if (plain.isEmpty() || plain.startsWith(QLatin1Char('<')))
      continue; // nothing to do, or someone already made it rich text
    if (plain.length() < 60 && !stored.isValid())
      continue; // short enough to sit on one line
    if (!stored.isValid())
      w->setProperty("whatlyPlainTip", plain);
    // A width on a one-cell table is the reliable way to constrain wrapping in
    // Qt's rich text; a width on a div is not honoured consistently.
    //
    // cellpadding is the clearance. Qt places a tooltip that will not fit below
    // the pointer above it instead, and clamps it to the screen — so it is never
    // cut off, but it does end up flush against the edge. Padding inside the box
    // cannot move the box, and does keep the text itself off the screen edge,
    // which is the part that reads as cramped. Replacing Qt's tooltip outright to
    // gain a few pixels of outer margin is not worth it.
    w->setToolTip(
        QStringLiteral("<qt><table width=\"%1\" cellpadding=\"6\" "
                       "cellspacing=\"0\" border=\"0\">"
                       "<tr><td>%2</td></tr></table></qt>")
            .arg(wrapAt)
            .arg(plain.toHtmlEscaped()));
  }
}

void SettingsWidget::closeEvent(QCloseEvent *event) {
  SettingsManager::instance().settings().setValue("settingsGeo",
                                                  this->saveGeometry());
  QWidget::closeEvent(event);
}

bool SettingsWidget::hasScrollOfItsOwn(QWidget *target, int angleDeltaY) const {
  for (QWidget *w = target; w && w != ui->scrollArea; w = w->parentWidget()) {
    auto *area = qobject_cast<QAbstractScrollArea *>(w);
    if (!area)
      continue;
    const QScrollBar *bar = area->verticalScrollBar();
    if (angleDeltaY > 0 && bar->value() > bar->minimum())
      return true;
    if (angleDeltaY < 0 && bar->value() < bar->maximum())
      return true;
    // Already at that end, so it has nothing left to give: the page takes the
    // gesture instead of the notch being lost. Only for a gesture that starts
    // here — one that scrolls a list down to its end keeps the list until the
    // hand stops, rather than running on into the page.
  }
  return false;
}

bool SettingsWidget::isChildOf(QObject *Of, QObject *self) {
  bool ischild = false;
  if (Of->findChild<QWidget *>(self->objectName())) {
    ischild = true;
  }
  return ischild;
}

SettingsWidget::~SettingsWidget() {
  themeSwitchTimer->stop();
  themeSwitchTimer->deleteLater();
  delete ui;
}

void SettingsWidget::refresh() {
  ui->themeComboBox->setCurrentIndex(themeIndexFromSettings());
  populatePrivacyBlur();
  populateFontFamilies();

  ui->cookieSize->setText(Utils::refreshCacheSize(persistentStoragePath()));
  ui->cacheSize->setText(
      StorageInfo::humanReadable(StorageInfo::directorySize(cachePath())));
}

void SettingsWidget::loadShortcuts() {
  auto *host = ui->shortcutsFormHost;
  if (!host || host->layout())
    return; // build once
  auto *form = new QFormLayout(host);
  form->setContentsMargins(0, 0, 0, 0);
  for (const Shortcuts::Def &d : Shortcuts::registered()) {
    auto *edit = new QKeySequenceEdit(Shortcuts::get(d.id), host);
    const QString id = d.id;
    connect(edit, &QKeySequenceEdit::editingFinished, this, [this, edit, id]() {
      const QKeySequence seq = edit->keySequence();
      const QString clash = Shortcuts::conflictId(id, seq);
      if (!clash.isEmpty()) {
        QMessageBox::warning(
            this, tr("Shortcut in use"),
            tr("That shortcut is already used by another action."));
        edit->setKeySequence(Shortcuts::get(id)); // revert
        return;
      }
      Shortcuts::set(id, seq);
    });
    form->addRow(d.label, edit);
  }
}

void SettingsWidget::on_clearCacheButton_clicked() {
  if (QMessageBox::question(
          this, tr("Clear cache"),
          tr("Clear the cache now? It will be re-downloaded as needed.")) !=
      QMessageBox::Yes)
    return;
  if (Utils::delete_cache(cachePath()))
    ui->cacheSize->setText(
        StorageInfo::humanReadable(StorageInfo::directorySize(cachePath())));
}

// Asks how to protect a profile archive. False if the user backs out; an empty
// *password means they chose to leave it unprotected.
static bool askArchivePassword(QWidget *parent, QString *password) {
  constexpr int kMinLength = 8;
  QDialog dialog(parent);
  dialog.setWindowTitle(QObject::tr("Export profile"));
  auto *layout = new QVBoxLayout(&dialog);
  auto *intro = new QLabel(
      QObject::tr("The archive will contain your logged-in WhatsApp session: "
                  "whoever opens it can use your account."),
      &dialog);
  intro->setWordWrap(true);
  layout->addWidget(intro);
  auto *protect =
      new QCheckBox(QObject::tr("Protect it with a password"), &dialog);
  protect->setChecked(true);
  layout->addWidget(protect);
  auto *first = new QLineEdit(&dialog);
  auto *second = new QLineEdit(&dialog);
  first->setPlaceholderText(
      QObject::tr("Password (at least %1 characters)").arg(kMinLength));
  second->setPlaceholderText(QObject::tr("Repeat the password"));
  for (QLineEdit *e : {first, second}) {
    e->setEchoMode(QLineEdit::Password);
    layout->addWidget(e);
    QObject::connect(protect, &QCheckBox::toggled, e, &QWidget::setEnabled);
  }
  auto *note = new QLabel(QObject::tr("If you forget the password, the archive "
                                      "cannot be recovered."),
                          &dialog);
  note->setWordWrap(true);
  layout->addWidget(note);
  auto *buttons = new QDialogButtonBox(
      QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  layout->addWidget(buttons);
  const auto update = [=] {
    buttons->button(QDialogButtonBox::Ok)
        ->setEnabled(!protect->isChecked() ||
                     (first->text().size() >= kMinLength &&
                      first->text() == second->text()));
  };
  QObject::connect(protect, &QCheckBox::toggled, &dialog, update);
  QObject::connect(first, &QLineEdit::textChanged, &dialog, update);
  QObject::connect(second, &QLineEdit::textChanged, &dialog, update);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog,
                   &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                   &QDialog::reject);
  update();
  if (dialog.exec() != QDialog::Accepted)
    return false;
  *password = protect->isChecked() ? first->text() : QString();
  return true;
}

void SettingsWidget::on_exportProfileButton_clicked() {
  QString password;
  if (!askArchivePassword(this, &password))
    return;
  const QString extension = password.isEmpty()
                                ? QStringLiteral(".tar.gz")
                                : QStringLiteral(".whatlybackup");
  QString path = QFileDialog::getSaveFileName(
      this, tr("Export profile"), QStringLiteral("whatly-profile") + extension,
      tr("Archives (%1)").arg(QLatin1Char('*') + extension));
  if (path.isEmpty())
    return;
  if (!path.endsWith(extension))
    path += extension;
  QString error;
  QApplication::setOverrideCursor(Qt::WaitCursor);
  const bool ok = Backup::exportProfile(path, &error, password);
  QApplication::restoreOverrideCursor();
  if (ok)
    QMessageBox::information(this, tr("Export profile"),
                             tr("Profile exported."));
  else
    QMessageBox::warning(this, tr("Export profile"), error);
}

void SettingsWidget::on_importProfileButton_clicked() {
  const QString path = QFileDialog::getOpenFileName(
      this, tr("Import profile"), QString(),
      tr("Archives (%1)").arg(QStringLiteral("*.whatlybackup *.tar.gz")));
  if (path.isEmpty())
    return;
  if (QMessageBox::warning(
          this, tr("Import profile"),
          tr("This overwrites the current account's data with the archive, "
             "then Whatly must be restarted. Continue?"),
          QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes)
    return;
  QString password;
  if (SealedFile::isSealed(path)) {
    bool ok = false;
    password = QInputDialog::getText(this, tr("Import profile"),
                                     tr("Password of the archive:"),
                                     QLineEdit::Password, QString(), &ok);
    if (!ok)
      return;
  }
  QString error;
  QApplication::setOverrideCursor(Qt::WaitCursor);
  const bool ok = Backup::importProfile(path, &error, password);
  QApplication::restoreOverrideCursor();
  if (ok)
    QMessageBox::information(
        this, tr("Import profile"),
        tr("Profile imported. Please restart Whatly."));
  else
    QMessageBox::warning(this, tr("Import profile"), error);
}

void SettingsWidget::updateDefaultUAButton(const QString engineUA) {
  bool isDefault =
      QString::compare(engineUA, defaultUserAgentStr, Qt::CaseInsensitive) == 0;
  ui->defaultUserAgentButton->setEnabled(!isDefault);

  if (ui->userAgentLineEdit->text().trimmed().isEmpty()) {
    ui->userAgentLineEdit->setText(engineUA);
  }
}

QString SettingsWidget::cachePath() { return engineCachePath; }

QString SettingsWidget::persistentStoragePath() {
  return enginePersistentStoragePath;
}

void SettingsWidget::on_deletePersistentData_clicked() {
  QMessageBox msgBox;
  msgBox.setText(tr("This will delete Persistent Data ! Persistent data includes "
                 "persistent cookies and Cache, and Quit the application."));
  msgBox.setIconPixmap(
      QPixmap(":/icons/information-line.png")
          .scaled(42, 42, Qt::KeepAspectRatio, Qt::SmoothTransformation));
  msgBox.setInformativeText(tr("Delete Cookies and Quit Application?"));
  msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
  msgBox.setDefaultButton(QMessageBox::No);
  int ret = msgBox.exec();
  switch (ret) {
  case QMessageBox::Yes: {
    clearAllData();
    qApp->quit();
    break;
  }
  case QMessageBox::No:
    break;
  }
}

void SettingsWidget::clearAllData() {
  Utils::delete_cache(this->cachePath());
  Utils::delete_cache(this->persistentStoragePath());
  refresh();
}

void SettingsWidget::on_notificationCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("disableNotificationPopups",
                                                  checked);
}

void SettingsWidget::on_notificationSoundCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("notificationSound", checked);
}

void SettingsWidget::on_muteAudioCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("muteAudio", checked);
  emit muteToggled(checked);
}

void SettingsWidget::on_autoPlayMediaCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("autoPlayMedia", checked);
  emit autoPlayMediaToggled(checked);
}

void SettingsWidget::on_defaultUserAgentButton_clicked() {
  ui->userAgentLineEdit->setText(defaultUserAgentStr);
  emit userAgentChanged(ui->userAgentLineEdit->text());
}

void SettingsWidget::on_userAgentLineEdit_textChanged(const QString &arg1) {
  bool isDefault = QString::compare(arg1.trimmed(), defaultUserAgentStr,
                                    Qt::CaseInsensitive) == 0;
  bool isPrevious =
      QString::compare(arg1.trimmed(),
                       SettingsManager::instance()
                           .settings()
                           .value("useragent", defaultUserAgentStr)
                           .toString(),
                       Qt::CaseInsensitive) == 0;

  if (isDefault == false && arg1.trimmed().isEmpty() == false) {
    ui->defaultUserAgentButton->setEnabled(false);
    ui->setUserAgent->setEnabled(false);
  }
  if (isPrevious == false && arg1.trimmed().isEmpty() == false) {
    ui->setUserAgent->setEnabled(true);
    ui->defaultUserAgentButton->setEnabled(true);
  }
  if (isPrevious) {
    ui->defaultUserAgentButton->setEnabled(true);
    ui->setUserAgent->setEnabled(false);
  }
}

void SettingsWidget::on_setUserAgent_clicked() {
  if (ui->userAgentLineEdit->text().trimmed().isEmpty()) {
    QMessageBox::information(this, QApplication::applicationDisplayName() + tr("| Error"),
                             tr("Cannot set an empty UserAgent String."));
    return;
  }
  emit userAgentChanged(ui->userAgentLineEdit->text());
}

void SettingsWidget::on_closeButtonActionComboBox_currentIndexChanged(
    int index) {
  SettingsManager::instance().settings().setValue("closeButtonActionCombo",
                                                  index);
}

void SettingsWidget::autoAppLockSetChecked(bool checked) {
  ui->appAutoLockcheckBox->blockSignals(true);
  ui->appAutoLockcheckBox->setChecked(checked);
  ui->appAutoLockcheckBox->blockSignals(false);
}

void SettingsWidget::updateAppLockPasswordViewer() {
  // Never reconstruct/show the passcode (stored hashed, issue #42); only show
  // whether one is set.
  this->setCurrentPasswordText(
      SettingsManager::instance().settings().value("asdfg").isValid()
          ? QString()
          : QStringLiteral("Require setup"));
}

void SettingsWidget::muteAudioSetChecked(bool checked) {
  ui->muteAudioCheckBox->blockSignals(true);
  ui->muteAudioCheckBox->setChecked(checked);
  ui->muteAudioCheckBox->blockSignals(false);
}

void SettingsWidget::appLockSetChecked(bool checked) {
  ui->applock_checkbox->blockSignals(true);
  ui->applock_checkbox->setChecked(checked);
  ui->applock_checkbox->blockSignals(false);
}

void SettingsWidget::appAutoLockingSetChecked(bool checked) {
  ui->appAutoLockcheckBox->blockSignals(true);
  ui->appAutoLockcheckBox->setChecked(checked);
  ui->appAutoLockcheckBox->blockSignals(false);
}

void SettingsWidget::setCurrentPasswordText(QString str) {
  ui->current_password->setStyleSheet(
      "QLineEdit[echoMode=\"2\"]{lineedit-password-character: 9899}");
  ui->current_password->setReadOnly(true);
  if (str == "Require setup") {
    ui->current_password->setEchoMode(QLineEdit::Normal);
    ui->current_password->setText(tr("Require setup"));
    ui->viewPassword->setVisible(false);
  } else {
    // The passcode is stored hashed and cannot (and must not) be shown, so the
    // field is only a fixed mask indicating one is set, and the reveal button is
    // gone (issue #42).
    ui->current_password->setEchoMode(QLineEdit::Password);
    ui->current_password->setText(QStringLiteral("passwordset"));
    ui->viewPassword->setVisible(false);
  }
}

void SettingsWidget::on_applock_checkbox_toggled(bool checked) {
  if (SettingsManager::instance().settings().value("asdfg").isValid()) {
    SettingsManager::instance().settings().setValue("lockscreen", checked);
  } else if (checked &&
             !SettingsManager::instance().settings().value("asdfg").isValid()) {
    SettingsManager::instance().settings().setValue("lockscreen", true);
    if (checked)
      showSetApplockPasswordDialog();
  } else {
    SettingsManager::instance().settings().setValue("lockscreen", false);
    if (checked)
      showSetApplockPasswordDialog();
  }
}

void SettingsWidget::showSetApplockPasswordDialog() {
  QMessageBox msgBox;
  msgBox.setText(tr("App lock is not configured."));
  msgBox.setIconPixmap(
      QPixmap(":/icons/information-line.png")
          .scaled(42, 42, Qt::KeepAspectRatio, Qt::SmoothTransformation));
  msgBox.setInformativeText(tr("Do you want to setup App lock now?"));
  msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
  int ret = msgBox.exec();
  if (ret == QMessageBox::Yes) {
    this->close();
    emit initLock();
  } else {
    ui->applock_checkbox->blockSignals(true);
    ui->applock_checkbox->setChecked(false);
    ui->applock_checkbox->blockSignals(false);
  }
}

void SettingsWidget::on_showShortcutsButton_clicked() {
  QWidget *sheet = new QWidget(this);
  sheet->setWindowTitle(QApplication::applicationDisplayName() +
                        " | Global shortcuts");

  sheet->setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
  sheet->move(this->geometry().center() - sheet->geometry().center());

  QVBoxLayout *layout = new QVBoxLayout(sheet);
  sheet->setLayout(layout);
  auto *w = qobject_cast<MainWindow *>(parent());
  if (w != 0) {
    foreach (QAction *action, w->actions()) {
      QString shortcutStr = action->shortcut().toString();
      if (shortcutStr.isEmpty() == false) {
        QLabel *label = new QLabel(
            action->text().remove("&") + "  |  " + shortcutStr, sheet);
        label->setAlignment(Qt::AlignHCenter);
        layout->addWidget(label);
      }
    }
  }
  sheet->setAttribute(Qt::WA_DeleteOnClose);
  sheet->show();
}

void SettingsWidget::on_showPermissionsButton_clicked() {
  PermissionDialog *permissionDialog = new PermissionDialog(this);
  permissionDialog->setWindowTitle(QApplication::applicationDisplayName() + " | " +
                                   tr("Feature permissions"));
  permissionDialog->setWindowFlag(Qt::Dialog);
  permissionDialog->setAttribute(Qt::WA_DeleteOnClose, true);
  permissionDialog->move(this->geometry().center() -
                         permissionDialog->geometry().center());
  // Clamp the minimum to the screen so the dialog still fits on a small display
  // such as a Linux phone (issue #239).
  int pdW = 485, pdH = 310;
  if (QScreen *scr = permissionDialog->screen()) {
    pdW = qMin(pdW, scr->availableSize().width());
    pdH = qMin(pdH, scr->availableSize().height());
  }
  permissionDialog->setMinimumSize(pdW, pdH);
  permissionDialog->adjustSize();
  permissionDialog->show();
}

void SettingsWidget::on_notificationTimeOutspinBox_valueChanged(int arg1) {
  SettingsManager::instance().settings().setValue("notificationTimeOut",
                                                  arg1 * 1000);
  emit notificationPopupTimeOutChanged();
}

void SettingsWidget::on_notificationCombo_currentIndexChanged(int index) {
  SettingsManager::instance().settings().setValue("notificationCombo", index);
}

void SettingsWidget::on_tryNotification_clicked() {
  emit notify("Lorem ipsum dolor sit amet, consectetur adipiscing elit...");
}

void SettingsWidget::on_useNativeFileDialog_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("useNativeFileDialog",
                                                  checked);
}

void SettingsWidget::on_startMinimized_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("startMinimized", checked);
  if (checked) // needs a tray icon — see on_hideTrayIconCheckBox_toggled
    ui->hideTrayIconCheckBox->setChecked(false);
}

void SettingsWidget::on_rememberWindowLayoutCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("rememberWindowLayout", checked);
}

void SettingsWidget::on_dismissEmojiPanelCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue(
      "webtweaks/dismissExpressionsPanel", checked);
  emit webTweaksChanged();
}

void SettingsWidget::on_hideTrayIconCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("hideTrayIcon", checked);
  // There is nothing to start minimised into, and nothing to click, once the
  // tray icon is gone — so turning this on quietly turns those two off instead
  // of leaving settings that silently do nothing. Each of them turns this one
  // back off the same way; the chain stops because only enabling excludes.
  if (checked) {
    ui->startMinimized->setChecked(false);
    ui->minimizeOnTrayIconClick->setChecked(false);
  }
  emit trayIconChanged();
}

void SettingsWidget::on_hideMutedStatusCheckBox_toggled(bool checked) {
  MutedStatus::setEnabled(checked);
  emit mutedStatusChanged();
}

void SettingsWidget::on_monochromeTrayIconCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("monochromeTrayIcon", checked);
  emit trayIconChanged();
}

void SettingsWidget::on_monochromeBadgeRedCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("monochromeBadgeRed", checked);
  emit trayIconChanged();
}

void SettingsWidget::on_autoRestartCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("autoRestartOnCrash", checked);
}

void SettingsWidget::on_lockOnMinimizeCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("lockOnHideToTray", checked);
}

void SettingsWidget::on_lockOnScreenLockCheckBox_toggled(bool checked) {
  ScreenLock::setEnabled(checked);
}
void SettingsWidget::on_webrtcShieldCheckBox_toggled(bool checked) {
  Performance::setWebrtcShield(checked);
}
void SettingsWidget::on_downloadLayoutComboBox_currentIndexChanged(int index) {
  DownloadFolders::setLayout(DownloadFolders::Layout(qBound(0, index, 2)));
}
void SettingsWidget::on_cleanLinksCheckBox_toggled(bool checked) {
  LinkCleaner::setEnabled(checked);
}
void SettingsWidget::on_mediaTestButton_clicked() {
  auto *dialog = new MediaTestDialog(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose); // also lets go of the camera
  dialog->show();
}

void SettingsWidget::on_focusModeCheckBox_toggled(bool checked) {
  FocusMode::setEnabled(checked);
  emit focusModeChanged();
}

void SettingsWidget::on_hdMediaCheckBox_toggled(bool checked) {
  HdMedia::setEnabled(checked);
  emit hdMediaChanged();
}
void SettingsWidget::on_undoSendCheckBox_toggled(bool checked) {
  UndoSend::setEnabled(checked);
  emit undoSendChanged();
}
void SettingsWidget::on_undoSendSecondsSpinBox_valueChanged(int arg1) {
  UndoSend::setSeconds(arg1);
  emit undoSendChanged();
}

void SettingsWidget::on_notificationBackendComboBox_currentIndexChanged(
    int index) {
  SettingsManager::instance().settings().setValue(
      "notificationBackend",
      ui->notificationBackendComboBox->itemData(index).toString());
}

void SettingsWidget::loadNotificationRules() {
  ui->dndCheckBox->blockSignals(true);
  ui->dndCheckBox->setChecked(NotificationRules::dndEnabled());
  ui->dndCheckBox->blockSignals(false);

  const QString fmt = QStringLiteral("HH:mm");
  ui->dndStartTimeEdit->blockSignals(true);
  ui->dndStartTimeEdit->setTime(QTime::fromString(NotificationRules::dndStart(), fmt));
  ui->dndStartTimeEdit->blockSignals(false);
  ui->dndEndTimeEdit->blockSignals(true);
  ui->dndEndTimeEdit->setTime(QTime::fromString(NotificationRules::dndEnd(), fmt));
  ui->dndEndTimeEdit->blockSignals(false);

  ui->keywordsLineEdit->setText(NotificationRules::keywords().join(QStringLiteral(", ")));
  ui->vipContactsLineEdit->setText(
      NotificationRules::vipContacts().join(QStringLiteral(", ")));
  ui->mutedContactsLineEdit->setText(
      NotificationRules::mutedContacts().join(QStringLiteral(", ")));

  ui->inlineReplyCheckBox->blockSignals(true);
  ui->inlineReplyCheckBox->setChecked(NotificationRules::inlineReplyEnabled());
  ui->inlineReplyCheckBox->blockSignals(false);

  const bool on = NotificationRules::dndEnabled();
  ui->dndStartTimeEdit->setEnabled(on);
  ui->dndEndTimeEdit->setEnabled(on);
}

void SettingsWidget::on_dndCheckBox_toggled(bool checked) {
  NotificationRules::setDndEnabled(checked);
  ui->dndStartTimeEdit->setEnabled(checked);
  ui->dndEndTimeEdit->setEnabled(checked);
}

void SettingsWidget::on_dndStartTimeEdit_timeChanged(const QTime &t) {
  NotificationRules::setDndStart(t.toString(QStringLiteral("HH:mm")));
}

void SettingsWidget::on_dndEndTimeEdit_timeChanged(const QTime &t) {
  NotificationRules::setDndEnd(t.toString(QStringLiteral("HH:mm")));
}

void SettingsWidget::on_keywordsLineEdit_editingFinished() {
  const QStringList words =
      ui->keywordsLineEdit->text().split(QLatin1Char(','), Qt::SkipEmptyParts);
  QStringList cleaned;
  for (const QString &w : words) {
    const QString t = w.trimmed();
    if (!t.isEmpty())
      cleaned << t;
  }
  NotificationRules::setKeywords(cleaned);
}

void SettingsWidget::on_vipContactsLineEdit_editingFinished() {
  NotificationRules::setVipContacts(
      ui->vipContactsLineEdit->text().split(QLatin1Char(','),
                                            Qt::SkipEmptyParts));
}

void SettingsWidget::on_mutedContactsLineEdit_editingFinished() {
  NotificationRules::setMutedContacts(
      ui->mutedContactsLineEdit->text().split(QLatin1Char(','),
                                              Qt::SkipEmptyParts));
}

void SettingsWidget::on_inlineReplyCheckBox_toggled(bool checked) {
  NotificationRules::setInlineReplyEnabled(checked);
}

void SettingsWidget::refreshJsAddonsList() {
  ui->jsAddonsList->blockSignals(true);
  ui->jsAddonsList->clear();
  const auto addons = CustomJs::addons();
  for (const CustomJs::Addon &a : addons) {
    auto *item = new QListWidgetItem(a.name, ui->jsAddonsList);
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setCheckState(a.enabled ? Qt::Checked : Qt::Unchecked);
    item->setData(Qt::UserRole, a.name);
  }
  ui->jsAddonsList->blockSignals(false);
  ui->removeJsAddonButton->setEnabled(ui->jsAddonsList->count() > 0);
}

void SettingsWidget::on_addJsAddonButton_clicked() {
  const QString path = QFileDialog::getOpenFileName(
      this, tr("Choose a JavaScript file"), QString(),
      tr("JavaScript (*.js);;All files (*)"));
  if (path.isEmpty())
    return;
  QString error;
  if (CustomJs::addFromFile(path, &error).isEmpty()) {
    QMessageBox::warning(this, tr("Could not add addon"), error);
    return;
  }
  refreshJsAddonsList();
  emit customJsChanged();
}

void SettingsWidget::on_removeJsAddonButton_clicked() {
  auto *item = ui->jsAddonsList->currentItem();
  if (!item)
    return;
  const QString name = item->data(Qt::UserRole).toString();
  if (QMessageBox::question(
          this, tr("Remove addon"),
          tr("Remove the addon \"%1\"? This deletes its file.").arg(name)) !=
      QMessageBox::Yes)
    return;
  CustomJs::remove(name);
  refreshJsAddonsList();
  emit customJsChanged();
}

void SettingsWidget::on_jsAddonsList_itemChanged(QListWidgetItem *item) {
  if (!item)
    return;
  CustomJs::setEnabled(item->data(Qt::UserRole).toString(),
                       item->checkState() == Qt::Checked);
  emit customJsChanged();
}

void SettingsWidget::on_autostartCheckBox_toggled(bool checked) {
  if (!Autostart::setEnabled(checked)) {
    // Roll the checkbox back if the entry could not be written/removed.
    ui->autostartCheckBox->blockSignals(true);
    ui->autostartCheckBox->setChecked(!checked);
    ui->autostartCheckBox->blockSignals(false);
  }
}

// Hiding the title bar means drawing the window's chrome ourselves, so it needs
// the custom frame. Rather than greying the option out until the user has found
// and understood the other one — which reads as the app refusing a setting for
// no stated reason — turning this on turns that on too.
void SettingsWidget::updateTitleBarOptionState() {
  ui->customWindowFrameCheckBox->blockSignals(true);
  ui->customWindowFrameCheckBox->setChecked(CustomTitleBar::isEnabled());
  ui->customWindowFrameCheckBox->blockSignals(false);
  ui->tabsInTitleBarCheckBox->blockSignals(true);
  ui->tabsInTitleBarCheckBox->setChecked(CustomTitleBar::tabsInTitleBar());
  ui->tabsInTitleBarCheckBox->blockSignals(false);
}

void SettingsWidget::on_customWindowFrameCheckBox_toggled(bool checked) {
  CustomTitleBar::setEnabled(checked);
  // Switching the frame off leaves the stored "hide the title bar" value alone,
  // so switching it back on restores what the user actually chose — but the
  // checkbox has to stop claiming a hidden title bar in the meantime.
  updateTitleBarOptionState();
}

void SettingsWidget::on_tabsInTitleBarCheckBox_toggled(bool checked) {
  CustomTitleBar::setTabsInTitleBar(checked);
  if (checked)
    CustomTitleBar::setEnabled(true);
  updateTitleBarOptionState();
}

void SettingsWidget::on_alwaysShowAccountTabsCheckBox_toggled(bool checked) {
  MainWindow::setAlwaysShowAccountTabs(checked);
  // Unlike the frame settings this one needs no restart: the strip is just
  // shown or hidden.
  if (auto *w = qobject_cast<MainWindow *>(parent()))
    w->refreshAccountStrip();
}

void SettingsWidget::on_restartNowButton_clicked() { emit restartRequested(); }

void SettingsWidget::on_checkUpdatesCheckBox_toggled(bool checked) {
  UpdateChecker::setEnabled(checked);
}

void SettingsWidget::on_themeToggleButtonCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue(
      "webtweaks/themeToggleButton", checked);
  emit webTweaksChanged();
}

void SettingsWidget::on_zoomButtonsCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("webtweaks/zoomButtons",
                                                  checked);
  emit webTweaksChanged();
}

void SettingsWidget::on_chatListStripButtonCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue(
      "webtweaks/chatListStripButton", checked);
  emit webTweaksChanged();
}

void SettingsWidget::on_privacyBlurButtonCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue(
      "webtweaks/privacyBlurButton", checked);
  emit webTweaksChanged();
}

void SettingsWidget::populatePrivacyBlur() {
  ui->privacyBlurComboBox->blockSignals(true);
  ui->privacyBlurComboBox->clear();
  const QString current = PrivacyBlur::currentLevelId();
  for (const PrivacyBlur::Level &level : PrivacyBlur::levels()) {
    ui->privacyBlurComboBox->addItem(level.name, level.id);
    if (level.id == current)
      ui->privacyBlurComboBox->setCurrentIndex(
          ui->privacyBlurComboBox->count() - 1);
  }
  ui->privacyBlurComboBox->blockSignals(false);
}

void SettingsWidget::on_privacyBlurComboBox_currentIndexChanged(int index) {
  PrivacyBlur::setCurrentLevelId(
      ui->privacyBlurComboBox->itemData(index).toString());
  emit privacyBlurChanged();
}

void SettingsWidget::populateChatListPreviewSize() {
  ui->chatListPreviewSizeComboBox->blockSignals(true);
  ui->chatListPreviewSizeComboBox->clear();
  const QString current = ChatListStrip::currentPreviewSizeId();
  for (const ChatListStrip::PreviewSize &size : ChatListStrip::previewSizes()) {
    ui->chatListPreviewSizeComboBox->addItem(size.name, size.id);
    if (size.id == current)
      ui->chatListPreviewSizeComboBox->setCurrentIndex(
          ui->chatListPreviewSizeComboBox->count() - 1);
  }
  ui->chatListPreviewSizeComboBox->blockSignals(false);
}

void SettingsWidget::on_chatListPreviewSizeComboBox_currentIndexChanged(
    int index) {
  ChatListStrip::setCurrentPreviewSizeId(
      ui->chatListPreviewSizeComboBox->itemData(index).toString());
  emit chatListStripChanged();
}

void SettingsWidget::on_identifyInLinkedDevicesCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("identifyInLinkedDevices",
                                                  checked);
  emit linkedDeviceNameChanged();
}

void SettingsWidget::on_linkedDeviceBrowserLineEdit_editingFinished() {
  // The browser name reported to the phone while linking. Empty means the stock
  // "Whatly" (unknown to WhatsApp, so the browser prefix is dropped for a clean
  // label); a recognised name such as Chrome is what makes phone-number linking
  // work (#43). Trim so a stray space does not read as a name.
  SettingsManager::instance().settings().setValue(
      "linkedDeviceBrowserName",
      ui->linkedDeviceBrowserLineEdit->text().trimmed());
  emit linkedDeviceNameChanged();
}

void SettingsWidget::on_appAutoLockcheckBox_toggled(bool checked) {
  if (SettingsManager::instance().settings().value("asdfg").isValid()) {
    SettingsManager::instance().settings().setValue("appAutoLocking", checked);
  } else {
    QMessageBox::information(this, tr("App Lock Setup"),
                             tr("Please setup the App lock password first."),
                             QMessageBox::Ok);
    if (SettingsManager::instance().settings().value("asdfg").isValid() ==
        false) {
      SettingsManager::instance().settings().setValue("appAutoLocking", false);
      autoAppLockSetChecked(false);
    }
  }
  emit appAutoLockChanged();
}

void SettingsWidget::on_autoLockDurationSpinbox_valueChanged(int arg1) {
  SettingsManager::instance().settings().setValue("autoLockDuration", arg1);
  emit appAutoLockChanged();
}

void SettingsWidget::on_resetAppAutoLockPushButton_clicked() {
  ui->appAutoLockcheckBox->setChecked(defaultAppAutoLock);
  ui->autoLockDurationSpinbox->setValue(defaultAppAutoLockDuration);
}

void SettingsWidget::on_minimizeOnTrayIconClick_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("minimizeOnTrayIconClick",
                                                  checked);
  if (checked) // needs a tray icon — see on_hideTrayIconCheckBox_toggled
    ui->hideTrayIconCheckBox->setChecked(false);
}

void SettingsWidget::on_minimizeOnlyFocusedWindowCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("minimizeOnlyFocusedWindow",
                                                  checked);
}

void SettingsWidget::on_changeDefaultDownloadLocationPb_clicked() {
  QFileDialog dialog(this);
  dialog.setFileMode(QFileDialog::Directory);
  dialog.setOption(QFileDialog::ShowDirsOnly);

  QString path;
  bool usenativeFileDialog = SettingsManager::instance()
                                 .settings()
                                 .value("useNativeFileDialog", true)
                                 .toBool();
  if (usenativeFileDialog == false) {
    path = QFileDialog::getExistingDirectory(
        this, tr("Select download directory"),
        SettingsManager::instance()
            .settings()
            .value("defaultDownloadLocation",
                   QStandardPaths::writableLocation(
                       QStandardPaths::DownloadLocation) +
                       QDir::separator() + QApplication::applicationDisplayName())
            .toString(),
        QFileDialog::DontUseNativeDialog);
  } else {
    path = QFileDialog::getSaveFileName(
        this, tr("Select download directory"),
        SettingsManager::instance()
            .settings()
            .value("defaultDownloadLocation",
                   QStandardPaths::writableLocation(
                       QStandardPaths::DownloadLocation) +
                       QDir::separator() + QApplication::applicationDisplayName())
            .toString());
  }

  if (!path.isNull() && !path.isEmpty()) {
    ui->defaultDownloadLocation->setText(path);
    SettingsManager::instance().settings().setValue("defaultDownloadLocation",
                                                    path);
  }
}

void SettingsWidget::on_userAgentLineEdit_editingFinished() {
  ui->userAgentLineEdit->home(true);
  ui->userAgentLineEdit->deselect();
}

void SettingsWidget::on_viewPassword_clicked() {
  ui->current_password->setEchoMode(QLineEdit::Normal);
  ui->viewPassword->setEnabled(false);
  ui->current_password->setFocus();
  QTimer *timer = new QTimer(this);
  timer->setInterval(5000);
  connect(timer, &QTimer::timeout, ui->current_password, [=]() {
    ui->current_password->setEchoMode(QLineEdit::Password);
    ui->viewPassword->setEnabled(true);
    timer->stop();
    timer->deleteLater();
  });
  timer->start();
}

void SettingsWidget::on_chnageCurrentPasswordPushButton_clicked() {
  if (SettingsManager::instance().settings().value("asdfg").isValid()) {
    QMessageBox msgBox;
    msgBox.setText(tr("You are about to change your current app lock password!"
                   "\n\nThis will LogOut your current session."
                   "\nYou may also require a complete restart of Application!"));
    msgBox.setIconPixmap(
        QPixmap(":/icons/information-line.png")
            .scaled(42, 42, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    msgBox.setInformativeText(tr("Do you want to proceed?"));
    msgBox.setStandardButtons(QMessageBox::Cancel);
    QPushButton *changePassword =
        new QPushButton(this->style()->standardIcon(QStyle::SP_DialogYesButton),
                        "Change password", nullptr);
    msgBox.addButton(changePassword, QMessageBox::NoRole);
    connect(changePassword, &QPushButton::clicked, changePassword, [=]() {
      this->close();
      emit changeLockPassword();
    });
    msgBox.exec();

  } else {
    SettingsManager::instance().settings().setValue("lockscreen", true);
    showSetApplockPasswordDialog();
  }
}

void SettingsWidget::keyPressEvent(QKeyEvent *e) {
  // Ctrl+W closes this page, exactly as Escape does. Everywhere else in Whatly
  // that key means "put the window away", and reading it as "put the app in the
  // tray" while Settings is the window in front is not what anyone pressing it
  // here means — this is a page you close, and it is the only window that is.
  // ...but a search in progress is what Escape undoes first. Closing the whole
  // page on the same key would throw away the filtered view and the page's own
  // position with it, and every search box anywhere behaves this way.
  if (e->key() == Qt::Key_Escape && m_searchBox && !m_searchBox->text().isEmpty()) {
    m_searchBox->clear();
    e->accept();
    return;
  }
  if (e->key() == Qt::Key_Escape ||
      (e->key() == Qt::Key_W && e->modifiers().testFlag(Qt::ControlModifier))) {
    this->close();
    e->accept();
    return;
  }

  QWidget::keyPressEvent(e);
}
