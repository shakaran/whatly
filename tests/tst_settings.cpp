// In-process coverage of SettingsWidget: construct it standalone and change the
// value of every data control (checkbox, combo, spin box, slider). Changing a
// value fires the same on_*_toggled / _valueChanged / _currentIndexChanged slot
// a real click would, but without pressing the action buttons that open file
// choosers or the permission/automatic-theme dialogs. A safety net rejects any
// dialog that still appears so nothing can block the run.
#include <memory>

#include <QtTest>
#include <QApplication>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QDesktopServices>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QLabel>
#include <QRegularExpression>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QMessageBox>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPlainTextEdit>
#include <QWebEngineScriptCollection>
#include <QWebEnginePage>
#include <QWebEngineView>
#include <QWebEngineProfile>
#include <QWebEngineSettings>

#include "aiassistant.h"
#include "chatnav.h"
#include "passlock.h"
#include "translator.h"
#include "chatreader.h"
#include "customtitlebar.h"
#include "mainwindow.h"
#include "messageproposal.h"
#include "accessibility.h"
#include "about.h"
#include "automatictheme.h"
#include "commandpalette.h"
#include "imageannotator.h"
#include "permissiondialog.h"
#include "rateapp.h"
#include "scheduledmessagesdialog.h"
#include "awaitingreply.h"
#include "messageevents.h"
#include "unreadinbox.h"
#include <QTreeWidget>
#include "bulkexport.h"
#include "lock.h"
#include "downloadfolders.h"
#include "downloadmanagerwidget.h"
#include "mediatest.h"
#include "debuglog.h"
#include "diagnostics.h"
#include "mediafetch.h"
#include "speechsettings.h"
#include "chatsearch.h"
#include "transcriber.h"
#include "voicenotes.h"
#include "typingprobe.h"
#include "webenginepage.h"
#include "webview.h"
#include "detachedaccountwindow.h"
#include "notificationpopup.h"
#include "safemode.h"
#include "scheduledmessages.h"
#include "waselectors.h"
#include "dictionaries.h"
#include "dictionaryrows.h"
#include "performance.h"
#include "quickcompose.h"
#include "settingsmanager.h"
#include "setupwizard.h"
#include "settingswidget.h"
#include "webengineprofilemanager.h"

// Lets a MainWindow be built without the first-run wizard, the update check, or
// anything being opened on the desktop of whoever runs this.
class Outside {
  static constexpr const char *kSchemes[] = {"http", "https", "file", "mailto",
                                             "whatsapp"};
  QTemporaryDir m_bin;
  const QByteArray m_path = qgetenv("PATH");

public:
  explicit Outside(QObject *sink) {
    SetupWizard::markCompleted();
    SettingsManager::instance().settings().setValue("checkForUpdates", false);
    for (const char *scheme : kSchemes)
      QDesktopServices::setUrlHandler(scheme, sink, "swallow");
    QFile stub(m_bin.filePath("xdg-open")); // also started by name
    if (stub.open(QIODevice::WriteOnly))
      stub.write("#!/bin/sh\nexit 0\n");
    stub.close();
    stub.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    qputenv("PATH", m_bin.path().toUtf8() + ':' + m_path);
  }
  ~Outside() {
    qputenv("PATH", m_path);
    for (const char *scheme : kSchemes)
      QDesktopServices::unsetUrlHandler(scheme);
  }
};

// Answers every request with the same JSON, and keeps what was asked.
class FakeService : public QTcpServer {
public:
  QByteArray asked;
  explicit FakeService(const QByteArray &json) {
    connect(this, &QTcpServer::newConnection, this, [this, json] {
      QTcpSocket *c = nextPendingConnection();
      connect(c, &QTcpSocket::readyRead, this, [this, c, json] {
        asked += c->readAll();
        const int head = asked.lastIndexOf("\r\n\r\n");
        if (head < 0 || !asked.endsWith('}'))
          return;
        c->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                 "Connection: close\r\nContent-Length: " +
                 QByteArray::number(json.size()) + "\r\n\r\n" + json);
        c->disconnectFromHost();
      });
    });
    listen(QHostAddress::LocalHost);
  }
  QString url() const {
    return QStringLiteral("http://127.0.0.1:%1/").arg(serverPort());
  }
};

class TstSettings : public QObject {
  Q_OBJECT
  QTimer m_modalCloser;
  QStringList m_closed; // what the closed dialogs said

public slots:
  // Instead of opening anything outside the app.
  void swallow(const QUrl &) {}

private slots:
  void initTestCase() {
    // Performance:: and NetworkProxy:: keep a machine-wide store that ignores
    // the application name, so setting it below is not enough to keep this test
    // out of the developer's real settings — exerciseEveryControl() drives every
    // spin box to its maximum and every combo through every value. ctest sets
    // this too; doing it here as well covers running the binary directly.
    qputenv("WHATLY_SETTINGS_APP", "whatly-test");
    QCoreApplication::setOrganizationName(QStringLiteral("shakaran"));
    QCoreApplication::setApplicationName(QStringLiteral("whatly-test"));
    // As tst_logic already does: redirects the per-account settings too, on the
    // platforms where QSettings is a file (it cannot redirect the Windows
    // registry, which is what the variable above is for).
    QStandardPaths::setTestModeEnabled(true);
    m_modalCloser.setInterval(25);
    connect(&m_modalCloser, &QTimer::timeout, this, [this] {
      for (QWidget *w : QApplication::topLevelWidgets())
        if (auto *d = qobject_cast<QDialog *>(w))
          if (d->isVisible()) {
            if (auto *box = qobject_cast<QMessageBox *>(d))
              m_closed << box->text();
            d->reject();
          }
    });
    m_modalCloser.start();
  }

  void exerciseEveryControl() {
    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());

    for (auto *cb : sw.findChildren<QCheckBox *>()) {
      cb->setChecked(!cb->isChecked());
      QTest::qWait(1);
      cb->setChecked(!cb->isChecked());
    }
    for (auto *combo : sw.findChildren<QComboBox *>())
      for (int i = 0; i < combo->count(); ++i)
        combo->setCurrentIndex(i);
    for (auto *sp : sw.findChildren<QSpinBox *>()) {
      sp->setValue(sp->minimum());
      sp->setValue(sp->maximum());
    }
    for (auto *sp : sw.findChildren<QDoubleSpinBox *>()) {
      sp->setValue(sp->minimum());
      sp->setValue(sp->maximum());
    }
    for (auto *sl : sw.findChildren<QSlider *>()) {
      sl->setValue(sl->minimum());
      sl->setValue(sl->maximum());
    }
    // Click the action buttons too: the file choosers, the permission dialog and
    // the automatic-theme setup all pop a dialog, which the modal closer above
    // cancels — so the button slot runs up to (and through) the cancel path
    // without blocking. QPointer guards against a slot that deletes widgets.
    QList<QPointer<QPushButton>> buttons;
    for (auto *b : sw.findChildren<QPushButton *>())
      buttons << b;
    for (const QPointer<QPushButton> &b : buttons) {
      if (b) {
        b->click();
        QTest::qWait(5);
      }
    }
    QTest::qWait(20); // let any queued slot work run
    QVERIFY(true);
  }

  // The collapsible sections are named for a Qt style-sheet selector
  // (QGroupBox#name), whose parser rejects non-ASCII — so the name must never be
  // derived from the translated title ("Básico", "IA/traducción"). Enforce the
  // index form, which is locale-independent by construction.
  void sectionNamesAreAsciiIdentifiers() {
    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    const QRegularExpression re(QStringLiteral("^whatlySection\\d+$"));
    int seen = 0;
    for (auto *g : sw.findChildren<QGroupBox *>()) {
      const QString n = g->objectName();
      if (!n.startsWith(QStringLiteral("whatlySection")))
        continue;
      ++seen;
      QVERIFY2(re.match(n).hasMatch(),
               qPrintable(QStringLiteral("section name not an ASCII index: ") + n));
    }
    QVERIFY(seen > 0); // the sections exist, so the check actually ran
  }

  // #13: "Hide tray icon" and the two settings that need a tray icon to work
  // (start minimised into the tray, minimise on tray-click) are mutually
  // exclusive, so the window can never be sent somewhere with no icon left to
  // bring it back.
  void traySettingsMutuallyExclusive() {
    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    auto *hide = sw.findChild<QCheckBox *>("hideTrayIconCheckBox");
    auto *startMin = sw.findChild<QCheckBox *>("startMinimized");
    auto *minClick = sw.findChild<QCheckBox *>("minimizeOnTrayIconClick");
    QVERIFY(hide && startMin && minClick);

    // Turning on "hide tray icon" turns the other two off.
    startMin->setChecked(true);
    minClick->setChecked(true);
    hide->setChecked(true);
    QVERIFY(!startMin->isChecked());
    QVERIFY(!minClick->isChecked());

    // Turning either of those back on turns "hide tray icon" off again — and the
    // chain stops there (only enabling excludes), so it can't loop.
    startMin->setChecked(true);
    QVERIFY(!hide->isChecked());
    hide->setChecked(true);
    QVERIFY(!startMin->isChecked());
    minClick->setChecked(true);
    QVERIFY(!hide->isChecked());
  }

  // #39, his own idea: a search box that filters the page down to the settings
  // that match — the real controls, still working where they stand, the way VLC's
  // preferences search behaves. So the test asks about visibility, not about a
  // list of results: there is no list.
  void searchingShowsTheSettingsThemselves() {
    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    auto *box = sw.findChild<QLineEdit *>("settingsSearchBox");
    auto *spell = sw.findChild<QCheckBox *>("spellCheckCheckBox");
    auto *gpu = sw.findChild<QCheckBox *>("disableGpuCheckBox");
    QVERIFY(box && spell && gpu);

    // Nothing typed: the page is whole, whatever section anything is in.
    QVERIFY(!spell->isHidden());
    QVERIFY(!gpu->isHidden());

    // A word from one setting hides the settings it is not in — and the control
    // that matched is the control itself, live, not a copy: ticking it here is
    // ticking the setting.
    box->setText(QStringLiteral("spelling"));
    QVERIFY(!spell->isHidden());
    QVERIFY(gpu->isHidden());
    const bool was = spell->isChecked();
    spell->setChecked(!was);
    QCOMPARE(SettingsManager::instance()
                 .settings()
                 .value(QStringLiteral("spellCheckEnabled"))
                 .toBool(),
             !was);
    spell->setChecked(was);

    // Cleared, and the page is back — including the sections that were closed
    // before the search opened them.
    box->clear();
    QVERIFY(!spell->isHidden());
    QVERIFY(!gpu->isHidden());

    // A word in no setting anywhere says so rather than showing a blank page.
    // isHidden() rather than isVisible() throughout: this window is never shown,
    // so nothing in it is ever "visible" — what is being tested is what the
    // search hid.
    auto *nothing = sw.findChild<QLabel *>("settingsSearchNothing");
    QVERIFY(nothing);
    QVERIFY(nothing->isHidden());
    box->setText(QStringLiteral("zzzznotasetting"));
    QVERIFY(gpu->isHidden());
    QVERIFY(spell->isHidden());
    QVERIFY(!nothing->isHidden());
    QVERIFY(nothing->text().contains(QStringLiteral("zzzznotasetting")));
    box->clear();
    QVERIFY(nothing->isHidden());
  }

  // #25: "Unload also minimised and hidden accounts" extends the unloading above
  // it and does nothing on its own, so it follows that box in and out of reach
  // instead of sitting there looking like it works.
  void unloadingWindowsFollowsUnloading() {
    QTemporaryDir cache, storage;
    Performance::setSuspendInactiveAccounts(false);
    Performance::setUnloadOffscreenWindows(false);
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    auto *unload =
        sw.findChild<QCheckBox *>("suspendInactiveAccountsCheckBox");
    auto *windows =
        sw.findChild<QCheckBox *>("unloadOffscreenWindowsCheckBox");
    QVERIFY(unload && windows);

    // Out of reach while the setting it extends is off — including on the way in,
    // which is the case a toggled() handler alone would miss.
    QVERIFY(!windows->isEnabled());
    unload->setChecked(true);
    QVERIFY(windows->isEnabled());

    // And it is the box that writes the setting, so a tick survives the page.
    windows->setChecked(true);
    QVERIFY(Performance::unloadOffscreenWindows());
    windows->setChecked(false);
    QVERIFY(!Performance::unloadOffscreenWindows());

    unload->setChecked(false);
    QVERIFY(!windows->isEnabled());
    Performance::setSuspendInactiveAccounts(false);
  }
  // The page's state is written for exactly one restart ("Restart now"), and his
  // question was whether an ordinary quit or an upgrade could ever replay it. Two
  // guarantees: reading it consumes it, and it is only replayed by the build that
  // wrote it — the sections are stored by position, which means nothing once a
  // version has added or reordered one.
  void theRestartStateIsConsumedAndVersionStamped() {
    QTemporaryDir cache, storage;
    QSettings &s = SettingsManager::instance().settings();
    for (const QString &key :
         {QStringLiteral("ui/settingsSections"), QStringLiteral("ui/settingsScroll"),
          QStringLiteral("ui/settingsGeometry"),
          QStringLiteral("ui/settingsUiVersion")})
      s.remove(key);

    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    const QList<QToolButton *> headers = sw.findChildren<QToolButton *>();
    QVERIFY(headers.size() > 3);

    // Written by a restart: the stamp goes with it.
    sw.saveUiState();
    QCOMPARE(s.value(QStringLiteral("ui/settingsUiVersion")).toString(),
             QString::fromLatin1(VERSIONSTR));
    QVERIFY(s.contains(QStringLiteral("ui/settingsSections")));

    // Read once, and gone: an ordinary launch afterwards has nothing to find.
    sw.restoreUiState();
    QVERIFY(!s.contains(QStringLiteral("ui/settingsSections")));
    QVERIFY(!s.contains(QStringLiteral("ui/settingsScroll")));
    QVERIFY(!s.contains(QStringLiteral("ui/settingsUiVersion")));

    // And a state left by another build is not replayed. Ask for every section
    // open, stamp it with a version that is not this one, and the page must keep
    // the accordion it has.
    QStringList all;
    for (int i = 0; i < 20; ++i)
      all << QString::number(i);
    s.setValue(QStringLiteral("ui/settingsSections"), all.join(QLatin1Char(',')));
    s.setValue(QStringLiteral("ui/settingsUiVersion"),
               QStringLiteral("0.0.0-not-this-build"));
    QList<bool> before;
    for (QToolButton *h : headers)
      before << h->isChecked();
    sw.restoreUiState();
    for (int i = 0; i < headers.size(); ++i)
      QCOMPARE(headers[i]->isChecked(), before[i]);
    QVERIFY(!s.contains(QStringLiteral("ui/settingsSections"))); // consumed even so
  }

  // Gert's request #6: the account tabs can move into the title bar, but only
  // where there is a custom title bar for them to move into. A stored "yes"
  // left over from before the custom frame was switched off must not produce a
  // window with neither a native title bar nor buttons of its own.
  void tabsInTitleBarNeedsCustomFrame() {
    const bool frame = CustomTitleBar::isEnabled();

    CustomTitleBar::setTabsInTitleBar(true);
    CustomTitleBar::setEnabled(false);
    QVERIFY(!CustomTitleBar::tabsInTitleBar());

    // Turning the frame back on restores the choice rather than losing it.
    CustomTitleBar::setEnabled(true);
    QVERIFY(CustomTitleBar::tabsInTitleBar());

    CustomTitleBar::setTabsInTitleBar(false);
    QVERIFY(!CustomTitleBar::tabsInTitleBar());

    CustomTitleBar::setEnabled(frame);
  }

  // ...so ticking "Hide the title bar" has to bring the custom frame with it.
  // Greying the box out until the user finds the other one reads as the app
  // refusing a setting for no stated reason, so it is granted instead.
  void hidingTitleBarSwitchesTheFrameOn() {
    const bool frame = CustomTitleBar::isEnabled();
    CustomTitleBar::setEnabled(false);
    CustomTitleBar::setTabsInTitleBar(false);

    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    auto *frameBox = sw.findChild<QCheckBox *>("customWindowFrameCheckBox");
    auto *tabsBox = sw.findChild<QCheckBox *>("tabsInTitleBarCheckBox");
    QVERIFY(frameBox && tabsBox);
    QVERIFY(tabsBox->isEnabled()); // never denied
    QVERIFY(!frameBox->isChecked());

    tabsBox->setChecked(true);
    QVERIFY(CustomTitleBar::isEnabled());
    QVERIFY(CustomTitleBar::tabsInTitleBar());
    QVERIFY(frameBox->isChecked()); // and the other box says so

    // Dropping the frame takes the title bar back, and the box stops claiming
    // otherwise — but the stored choice survives for when it is switched on.
    frameBox->setChecked(false);
    QVERIFY(!CustomTitleBar::tabsInTitleBar());
    QVERIFY(!tabsBox->isChecked());
    frameBox->setChecked(true);
    QVERIFY(CustomTitleBar::tabsInTitleBar());

    CustomTitleBar::setEnabled(frame);
    CustomTitleBar::setTabsInTitleBar(false);
  }

  // #9: the settings page is a set of collapsible accordion sections — an arrow
  // header (▾ open / ▸ collapsed) per group that shows/hides the whole group.
  // Only the first is open on launch, and toggling a header reveals/hides its
  // group box.
  void collapsibleSections() {
    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());

    QList<QToolButton *> headers;
    for (auto *tb : sw.findChildren<QToolButton *>())
      if (tb->arrowType() == Qt::DownArrow || tb->arrowType() == Qt::RightArrow)
        headers << tb;
    // The new sub-sections plus the pre-existing groups.
    QVERIFY(headers.size() >= 7);

    // Exactly one section is open on launch.
    int open = 0;
    for (auto *h : headers)
      if (h->isChecked())
        ++open;
    QCOMPARE(open, 1);

    // A collapsed header's group box is hidden; toggling the header reveals it
    // and toggling again hides it (the arrow tracks the state).
    QToolButton *collapsed = nullptr;
    for (auto *h : headers)
      if (!h->isChecked()) {
        collapsed = h;
        break;
      }
    QVERIFY(collapsed);
    QWidget *section = collapsed->parentWidget();
    QVERIFY(section);
    QGroupBox *box = nullptr;
    for (auto *b : section->findChildren<QGroupBox *>())
      if (b->parentWidget() == section) {
        box = b;
        break;
      }
    QVERIFY(box);
    QVERIFY(!box->isVisibleTo(section)); // collapsed to just its header

    collapsed->setChecked(true);
    QVERIFY(box->isVisibleTo(section));
    QCOMPARE(collapsed->arrowType(), Qt::DownArrow);

    collapsed->setChecked(false);
    QVERIFY(!box->isVisibleTo(section));
    QCOMPARE(collapsed->arrowType(), Qt::RightArrow);
  }

  // Quick-compose overlay (#4): emits submitted() with trimmed values only when
  // both fields have content, and stays put (no signal) otherwise.
  void quickComposeSubmit() {
    QuickCompose qc;
    auto *recipient = qc.findChildren<QLineEdit *>().value(0);
    auto *message = qc.findChildren<QLineEdit *>().value(1);
    QVERIFY(recipient && message);

    QSignalSpy spy(&qc, &QuickCompose::submitted);

    // Missing message: no send.
    recipient->setText(QStringLiteral("  Alice  "));
    message->clear();
    QMetaObject::invokeMethod(&qc, "trySend");
    QCOMPARE(spy.count(), 0);

    // Both present: one send, with trimmed values.
    message->setText(QStringLiteral("  hola  "));
    QMetaObject::invokeMethod(&qc, "trySend");
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().at(0).toString(), QStringLiteral("Alice"));
    QCOMPARE(spy.first().at(1).toString(), QStringLiteral("hola"));
  }

  // The wheel in Settings: the page scrolls when the pointer is on the page, the
  // thing under the pointer scrolls when it has content of its own, and whichever
  // of the two the gesture started on keeps the rest of it.
  void wheelStaysWithWhatItStartedOn() {
    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());

    auto *page = sw.findChild<QScrollArea *>(QStringLiteral("scrollArea"));
    auto *list = sw.findChild<QListWidget *>(QStringLiteral("jsAddonsList"));
    auto *combo =
        sw.findChild<QComboBox *>(QStringLiteral("spellCheckLanguageComboBox"));
    auto *control = sw.findChildren<QSpinBox *>().value(0);
    // The interface scale is a QDoubleSpinBox — a sibling of QSpinBox, not a
    // subclass — which is exactly how it slipped through the guard and let a wheel
    // scrolling the page set the whole interface to half size at the next launch.
    auto *scale =
        sw.findChild<QDoubleSpinBox *>(QStringLiteral("interfaceScaleSpinBox"));
    QVERIFY(page && list && combo && combo->view() && control && scale);

    // Give both scrollbars somewhere to go, since this window is never shown and
    // so was never laid out against real content.
    QScrollBar *pageBar = page->verticalScrollBar();
    pageBar->setRange(0, 1000);
    pageBar->setSingleStep(10);
    QScrollBar *listBar = list->verticalScrollBar();
    listBar->setRange(0, 1000);

    auto turn = [](QWidget *at, int notches) {
      QWheelEvent ev(QPointF(2, 2), at->mapToGlobal(QPointF(2, 2)), QPoint(),
                     QPoint(0, 120 * notches), Qt::NoButton, Qt::NoModifier,
                     Qt::NoScrollPhase, false);
      QApplication::sendEvent(at, &ev);
    };
    // Nothing separates one turn of a mouse wheel from the next but a pause.
    auto letGo = [] { QTest::qWait(500); };

    // On a spin box: the page moves, and the box keeps its value — a wheel must
    // not change a setting the pointer merely passed over.
    const int before = control->value();
    pageBar->setValue(100);
    turn(control, -1);
    QVERIFY(pageBar->value() > 100);
    QCOMPARE(control->value(), before);

    // The same on a double spin box, and on this one in particular: a stored 0.5
    // interface scale is not visible until the app is restarted, so a wheel that
    // could set it left no way to connect the half-size window to what caused it.
    letGo();
    const double scaleBefore = scale->value();
    pageBar->setValue(100);
    turn(scale, -1);
    QVERIFY(pageBar->value() > 100);
    QCOMPARE(scale->value(), scaleBefore);

    // On the open language list: the page stays exactly where it was. It is a
    // window of its own, so scrolling the page leaves it floating in mid-air over
    // settings it has nothing to do with.
    letGo();
    pageBar->setValue(100);
    listBar->setValue(500);
    turn(combo->view()->viewport(), -1);
    QCOMPARE(pageBar->value(), 100);

    // On a list inside the page that has more to show: also the list's own.
    letGo();
    turn(list->viewport(), -1);
    QCOMPARE(pageBar->value(), 100);

    // But a page scroll that crosses that same list carries on down the page,
    // instead of dying the moment the pointer touches it.
    letGo();
    turn(control, -1);
    const int crossing = pageBar->value();
    turn(list->viewport(), -1);
    QVERIFY(pageBar->value() > crossing);
  }

  // English is the language the interface is written in, so there is no en.ts to
  // compile and no en.qm for the picker to list — which left it the one language
  // that could not be chosen. A system already in English gets it from "System
  // default"; on a system in anything else there was no route to English at all,
  // and none back out of a translation once one had been picked.
  void englishIsOfferedAsAnInterfaceLanguage() {
    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    auto *combo = sw.findChild<QComboBox *>(QStringLiteral("languageComboBox"));
    QVERIFY(combo);

    const int en = combo->findData(QStringLiteral("en"));
    QVERIFY2(en >= 0, "English is missing from the interface language picker");
    // Named in itself and left untranslated, like every other entry, so someone
    // who cannot read the current interface language can still find their own.
    // Never through languageLabel(), which answers "American English" for a bare
    // "en" because Qt fills in the likeliest territory.
    QCOMPARE(combo->itemText(en), QStringLiteral("English"));

    // In code order with the rest rather than bolted onto either end: after
    // el_GR, before eo.
    const int eo = combo->findData(QStringLiteral("eo"));
    if (eo >= 0)
      QVERIFY(en < eo);
    // "System default" stays first: following the system is still the default,
    // and English is a choice like any other.
    QCOMPARE(combo->itemData(0).toString(), QString());

    // The entry carries no catalogue, which is the whole mechanism — with "en"
    // stored, installTranslations() finds nothing to load and the untranslated
    // source is what shows.
    QVERIFY(!QFile::exists(QStringLiteral(":/i18n/en.qm")));
    QVERIFY(!QFile::exists(QStringLiteral(":/i18n/en_US.qm")));
  }

  // Dogfood round 18, two findings against the spell-check picker.
  //
  // One: the language box shows a summary of what is ticked, but which language is
  // being checked can be changed from the tray menu or the keyboard — and an open
  // Settings page went on showing "3 languages" while one of the three was doing
  // the work, because it only re-read that line when the picker itself was used.
  //
  // Two: the box is editable so it can show that summary, which is exactly why a
  // click on it did nothing — an editable combo opens its list from the arrow alone.
  void languageBoxFollowsTheFocusAndOpensOnClick() {
    QTemporaryDir dicts;
    QVERIFY(dicts.isValid());
    for (const QString &n : {"eo", "en_US", "es_ES"}) {
      QFile f(dicts.filePath(n + QStringLiteral(".bdic")));
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("BDIC-stub");
      f.close();
    }
    // Set before constructing: the picker is filled during construction.
    qputenv("QTWEBENGINE_DICTIONARIES_PATH", dicts.path().toLocal8Bit());
    auto &s = SettingsManager::instance().settings();
    s.setValue(QStringLiteral("spellCheckEnabled"), true);
    s.setValue(QStringLiteral("spellCheckLanguages"),
               QStringList{QStringLiteral("en_US"), QStringLiteral("eo"),
                           QStringLiteral("es_ES")});
    s.remove(QStringLiteral("spellCheckFocus"));

    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    auto *combo =
        sw.findChild<QComboBox *>(QStringLiteral("spellCheckLanguageComboBox"));
    QVERIFY(combo && combo->lineEdit());

    // Three ticked, none focused: the count.
    QCOMPARE(combo->lineEdit()->text(), QStringLiteral("3 languages"));

    // Every English dictionary used to read "American English": the label was built
    // from the language alone, and Qt fills the dropped territory back in with the
    // likeliest one. Two English variants must not share a name.
    const QString us = Dictionaries::languageLabel(QStringLiteral("en_US"));
    const QString gb = Dictionaries::languageLabel(QStringLiteral("en_GB"));
    QVERIFY(us != gb);
    QVERIFY(gb.startsWith(QStringLiteral("British")));
    QVERIFY(Dictionaries::languageLabel(QStringLiteral("en_AU"))
                .startsWith(QStringLiteral("Australian")));
    // The other half of it: CLDR gives its *default* variant the bare name, so
    // "português" is the Brazilian one and "español" the Argentinian one, and
    // neither said so. The territory has to be named for those.
    QVERIFY(Dictionaries::languageLabel(QStringLiteral("pt_BR"))
                .contains(QStringLiteral("Brasil")));
    QVERIFY(Dictionaries::languageLabel(QStringLiteral("es_AR"))
                .contains(QStringLiteral("Argentina")));
    QVERIFY(Dictionaries::languageLabel(QStringLiteral("pt_BR")) !=
            Dictionaries::languageLabel(QStringLiteral("pt_PT")));
    // ...and exactly once: "español de España" has its territory taken out of the
    // name before it goes back in as the qualifier, so the whole list keeps one
    // shape and the Spanish entries read alike.
    QCOMPARE(Dictionaries::languageLabel(QStringLiteral("es_ES")),
             QStringLiteral("español (España)"));
    QCOMPARE(Dictionaries::languageLabel(QStringLiteral("es_MX")),
             QStringLiteral("español (México)"));
    // The bundle ships both of these and Qt reads them as one locale, so the label
    // has to keep them apart — and say what the variant is rather than printing the
    // raw code, which told a reader nothing.
    QVERIFY(Dictionaries::languageLabel(QStringLiteral("de_DE")) !=
            Dictionaries::languageLabel(QStringLiteral("de_DE_neu")));
    QVERIFY(Dictionaries::languageLabel(QStringLiteral("de_DE_neu"))
                .contains(QStringLiteral("neu")));
    QVERIFY(!Dictionaries::languageLabel(QStringLiteral("de_DE_neu"))
                 .contains(QStringLiteral("de_DE_neu")));
    QCOMPARE(Dictionaries::languageLabel(QStringLiteral("eo")),
             QStringLiteral("Esperanto (eo)"));
    QCOMPARE(Dictionaries::languageLabel(QStringLiteral("zz_ZZ")),
             QStringLiteral("zz_ZZ"));

    // What the tray menu and Ctrl+Alt+S do, followed by the call MainWindow makes.
    Dictionaries::setFocusedDictionary(QStringLiteral("eo"));
    sw.updateSpellCheckSummary();
    QCOMPARE(combo->lineEdit()->text(), QStringLiteral("eo of 3 chosen"));

    // ...and back again, so the line is not one-way.
    Dictionaries::setFocusedDictionary(QString());
    sw.updateSpellCheckSummary();
    QCOMPARE(combo->lineEdit()->text(), QStringLiteral("3 languages"));

    // A click anywhere on the box opens the list — deferred to the next turn of
    // the event loop, so the release that follows the press cannot be mistaken for
    // a click outside a list that has only just appeared (which made it flash and
    // vanish). Closing again is Qt's own doing: with the list open it holds the
    // mouse, and a synthesised press cannot reproduce that grab, so this checks
    // only the half that is ours.
    QVERIFY(combo->view());
    QVERIFY(!combo->view()->isVisible());
    QTest::mousePress(combo->lineEdit(), Qt::LeftButton);
    QTest::mouseRelease(combo->lineEdit(), Qt::LeftButton);
    QVERIFY2(combo->view()->isVisible(),
             "a click on the box must open the list and it must survive the "
             "release that follows");
    combo->hidePopup();
    // What this cannot check: the list flashing up and vanishing again, which is
    // what the click used to do. That needs the mouse grab a shown popup takes, and
    // a synthesised release goes to the line edit rather than to the list, so it
    // stays open here either way. The fix for it — handing the click to the arrow so
    // Qt's own path swallows the release — is verified by hand; this pins the part
    // that can be: that clicking the box opens the list at all.

    s.remove(QStringLiteral("spellCheckLanguages"));
    s.remove(QStringLiteral("spellCheckFocus"));
    qunsetenv("QTWEBENGINE_DICTIONARIES_PATH");
  }

  // The language list is also where dictionaries are got and got rid of (#46): a
  // language the catalogue offers but the disk has not, fetched by pressing the
  // arrow on its own row, then deleted by pressing the bin on it. The catalogue is
  // a directory served over file://, so the manager fetches the manifest and the
  // .bdic through the same code path as the release does — hash check and all —
  // while the test itself touches no network.
  void aRowDownloadsAndDeletesItsDictionary() {
    // Made-up codes: a real one may be installed in /usr/share/hunspell-bdic, and
    // then it counts as bundled and has no bin.
    QTemporaryDir served;
    QVERIFY(served.isValid());
    const QByteArray body = QByteArrayLiteral("BDIC") + QByteArray(4096, 'd');
    {
      QFile asset(served.filePath(QStringLiteral("zz_BB.bdic")));
      QVERIFY(asset.open(QIODevice::WriteOnly));
      asset.write(body);
    }
    const QString sha = QString::fromLatin1(
        QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex());
    {
      QFile manifest(served.filePath(QStringLiteral("manifest.json")));
      QVERIFY(manifest.open(QIODevice::WriteOnly));
      manifest.write(QStringLiteral("{\"dictionaries\":[{\"code\":\"zz_BB\","
                                    "\"size\":%1,\"sha256\":\"%2\"}]}")
                         .arg(body.size())
                         .arg(sha)
                         .toUtf8());
    }
    qputenv("WHATLY_DICT_BASE_URL",
            QUrl::fromLocalFile(served.path()).toString().toUtf8());

    // One dictionary already in place, in the very directory a download lands in,
    // so the list has a row of each kind. initTestCase's test mode is what keeps
    // that directory out of the real profile.
    const QString userDir = Dictionaries::userDictionaryPath();
    QVERIFY(!userDir.isEmpty());
    QVERIFY(QDir().mkpath(userDir));
    const QString mine = QDir(userDir).filePath(QStringLiteral("zz_AA.bdic"));
    const QString fetched = QDir(userDir).filePath(QStringLiteral("zz_BB.bdic"));
    QFile::remove(fetched);
    {
      QFile f(mine);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("BDIC-stub");
    }
    QSettings &s = SettingsManager::instance().settings();
    // Something chosen already, so the one-time "fetch the system locale's
    // dictionary" step stays out of the way of what is being tested here.
    s.setValue(QStringLiteral("spellCheckLanguages"),
               QStringList{QStringLiteral("zz_AA")});

    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    auto *combo =
        sw.findChild<QComboBox *>(QStringLiteral("spellCheckLanguageComboBox"));
    QVERIFY(combo);
    QAbstractItemModel *model = combo->model();
    const auto rowOf = [model](const char *code) {
      for (int i = 0; i < model->rowCount(); ++i)
        if (model->index(i, 0).data(DictionaryRows::CodeRole).toString() ==
            QLatin1String(code))
          return i;
      return -1;
    };

    // The catalogue is fetched asynchronously; its language turns up as a row.
    QTRY_VERIFY_WITH_TIMEOUT(rowOf("zz_BB") >= 0, 5000);
    QModelIndex row = model->index(rowOf("zz_BB"), 0);
    QVERIFY(!row.data(DictionaryRows::InstalledRole).toBool());
    QCOMPARE(row.data(DictionaryRows::ActionRole).toInt(),
             int(DictionaryRows::Action::Download));
    // Greyed, because there is nothing yet to check spelling against.
    QVERIFY(!(model->flags(row) & Qt::ItemIsEnabled));
    QVERIFY(row.data(Qt::ToolTipRole).toString().contains(QLatin1String("zz_BB")));

    const QModelIndex have = model->index(rowOf("zz_AA"), 0);
    QVERIFY(have.data(DictionaryRows::InstalledRole).toBool());
    QCOMPARE(have.data(DictionaryRows::ActionRole).toInt(),
             int(DictionaryRows::Action::Delete));
    QCOMPARE(have.data(Qt::CheckStateRole).toInt(), int(Qt::Checked));

    // Press the row's button where the delegate paints it — the same rectangle the
    // click handler hit-tests, which is the point of it being one function.
    combo->showPopup();
    QAbstractItemView *view = combo->view();
    QVERIFY(view);
    const auto pressTheButton = [view](const QModelIndex &at) {
      const QPoint on =
          DictionaryRowDelegate::actionRect(view->visualRect(at)).center();
      QMouseEvent release(QEvent::MouseButtonRelease, QPointF(on),
                          QPointF(view->viewport()->mapToGlobal(on)),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(view->viewport(), &release);
    };

    pressTheButton(model->index(rowOf("zz_BB"), 0));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(fetched), 5000);
    // It lands ticked and deletable, and it is in what Chromium is given, with no
    // restart in between.
    row = model->index(rowOf("zz_BB"), 0);
    QVERIFY(row.data(DictionaryRows::InstalledRole).toBool());
    QCOMPARE(row.data(DictionaryRows::ActionRole).toInt(),
             int(DictionaryRows::Action::Delete));
    QCOMPARE(row.data(Qt::CheckStateRole).toInt(), int(Qt::Checked));
    QVERIFY(Dictionaries::selectedDictionaries().contains(QStringLiteral("zz_BB")));

    // The bin takes it away again, and its row goes back to offering the download.
    pressTheButton(model->index(rowOf("zz_BB"), 0));
    QVERIFY(!QFileInfo::exists(fetched));
    row = model->index(rowOf("zz_BB"), 0);
    QCOMPARE(row.data(DictionaryRows::ActionRole).toInt(),
             int(DictionaryRows::Action::Download));
    // The choice outlives the file: deleting a dictionary must not make the user
    // find its language in the list a second time.
    QVERIFY(s.value(QStringLiteral("spellCheckLanguages"))
                .toStringList()
                .contains(QStringLiteral("zz_BB")));
    QVERIFY(!Dictionaries::selectedDictionaries().contains(QStringLiteral("zz_BB")));

    combo->hidePopup();
    QFile::remove(mine);
    s.remove(QStringLiteral("spellCheckLanguages"));
    qunsetenv("WHATLY_DICT_BASE_URL");
  }

  // A catalogue that cannot be fetched must say so. It failed silently once, and a
  // list showing only the installed language looked exactly like a list of every
  // language there is — the reason this row exists at all.
  void aFailedCatalogueSaysSoAndCanBeRetried() {
    QTemporaryDir nothing; // a base URL with no manifest.json in it
    QVERIFY(nothing.isValid());
    qputenv("WHATLY_DICT_BASE_URL",
            QUrl::fromLocalFile(nothing.path()).toString().toUtf8());

    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    auto *combo =
        sw.findChild<QComboBox *>(QStringLiteral("spellCheckLanguageComboBox"));
    QVERIFY(combo);
    QAbstractItemModel *model = combo->model();

    // The notice is only shown once the retries are spent, so a fetch that works on
    // the second attempt never flashes it.
    const auto noticeRow = [model]() {
      for (int i = 0; i < model->rowCount(); ++i)
        if (model->index(i, 0).data(DictionaryRows::CodeRole).toString().isEmpty())
          return i;
      return -1;
    };
    QTRY_VERIFY_WITH_TIMEOUT(noticeRow() >= 0, 15000);
    const QModelIndex notice = model->index(noticeRow(), 0);
    QVERIFY(notice.data(Qt::DisplayRole).toString().contains(
        QStringLiteral("again")));
    QVERIFY(!notice.data(Qt::ToolTipRole).toString().isEmpty()); // why it failed
    // Nothing to tick on it, and no button: it stands for no language.
    QVERIFY(!(model->flags(notice) & Qt::ItemIsUserCheckable));
    QCOMPARE(notice.data(DictionaryRows::ActionRole).toInt(),
             int(DictionaryRows::Action::None));

    // Clicking it anywhere asks again, and says that it is asking.
    combo->showPopup();
    QAbstractItemView *view = combo->view();
    QVERIFY(view);
    const QPoint on = view->visualRect(notice).center();
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(on),
                        QPointF(view->viewport()->mapToGlobal(on)),
                        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &release);
    QVERIFY(model->index(noticeRow(), 0).data(Qt::DisplayRole).toString().contains(
        QStringLiteral("Fetching")));

    combo->hidePopup();
    qunsetenv("WHATLY_DICT_BASE_URL");
  }

  // Issue #148: Qt leaves screen capture off, which made sharing a screen fail
  // silently once a source had been picked. Every account needs it on.
  void screenCaptureIsEnabledForEveryAccount() {
    auto &manager = WebEngineProfileManager::instance();
    for (const QString &account : {QString(), QStringLiteral("capture-test")})
      QVERIFY(manager.profileFor(account)->settings()->testAttribute(
          QWebEngineSettings::ScreenCaptureEnabled));
  }

  // WhatsApp Web's header carries the chat's name without a title attribute, and
  // a titled subtitle under it; emoji are images. A reminder needs the name.
  void chatNameComesFromTheHeaderTitle() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    const char *html = R"HTML(<div id="main"><header>
<span data-testid="conversation-info-header-chat-title" dir="auto">Bob <img alt="🎉"></span>
<span title="last seen today">last seen today</span></header></div>)HTML";
    page.setHtml(QString::fromUtf8(html));
    QVERIFY(loaded.wait(15000));
    QString name;
    page.runJavaScript(ChatNav::currentChatNameScript(),
                       [&](const QVariant &v) { name = v.toString(); });
    QTRY_COMPARE_WITH_TIMEOUT(name, QStringLiteral("Bob 🎉"), 15000);
  }

  // The reader against a page shaped like WhatsApp Web's. Opening a chat swaps
  // the header at once and the messages 1500 ms later, which is the case that
  // could hand back one chat's messages under another's name.
  void chatReaderReadsTheRightChat() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    // Not inside QStringLiteral: moc loses the whole class over a raw string there.
    const char *html = R"HTML(
<div id="pane-side">
 <div role="row"><span title="Ana">Ana</span><span title="see you">see you</span><span>2</span></div>
 <div role="row"><span title="Bob 🎉">Bob</span><span>10:00</span></div>
</div><div id="main"></div>
<script>
function msgs(who){return '<div role="row"><div data-pre-plain-text="[10:01, 1/2/2026] '+who+
 ': "><span class="selectable-text">hi from '+who+'</span></div></div>';}
document.querySelectorAll('#pane-side [role=row]').forEach(function(r){
 r.addEventListener('click',function(){
  var n=r.querySelector('span').title, m=document.querySelector('#main');
  var old=m.querySelector('.b'); old=old?old.innerHTML:'';
  m.innerHTML='<header><span data-testid="conversation-info-header-chat-title" dir="auto">'+
   n.replace('🎉','<img alt="🎉">')+'</span><span title="last seen">last seen</span></header><div class="b">'+old+'</div>';
  setTimeout(function(){m.querySelector('.b').innerHTML=msgs(n);},1500);
 });});
</script>)HTML";
    page.setHtml(QString::fromUtf8(html));
    QVERIFY(loaded.wait(15000));

    ChatReader reader;
    int status = 0;
    QJsonObject body;
    auto run = [&](LocalApi::ReadCommand cmd) {
      status = 0;
      reader.read(&page, cmd, [&](int s, const QByteArray &json) {
        status = s;
        body = QJsonDocument::fromJson(json).object();
      });
    };
    using Kind = LocalApi::ReadCommand::Kind;

    run({Kind::Chats, 10, false, {}});
    QTRY_COMPARE_WITH_TIMEOUT(status, 200, 15000);
    QCOMPARE(body["chats"].toArray().size(), 2);
    run({Kind::Chats, 10, true, {}});
    QTRY_COMPARE_WITH_TIMEOUT(status, 200, 15000);
    QCOMPARE(body["chats"].toArray().size(), 1);
    QCOMPARE(body["chats"][0]["unread"].toInt(), 2);
    QCOMPARE(body["chats"][0]["preview"].toString(), QStringLiteral("see you"));

    run({Kind::Messages, 10, false, {}}); // nothing open yet
    QTRY_COMPARE_WITH_TIMEOUT(status, 404, 15000);

    for (const QString &name : {QStringLiteral("Ana"), QStringLiteral("Bob 🎉")}) {
      run({Kind::Messages, 10, false, name});
      // A second read while one is in flight is refused, not mixed in.
      int second = 0;
      reader.read(&page, {Kind::Chats, 1, false, {}},
                  [&](int s, const QByteArray &) { second = s; });
      QCOMPARE(second, 409);
      QTRY_COMPARE_WITH_TIMEOUT(status, 200, 15000);
      QCOMPARE(body["chat"].toString(), name);
      QCOMPARE(body["messages"].toArray().size(), 1);
      QCOMPARE(body["messages"][0]["from"].toString(), name);
      QCOMPARE(body["messages"][0]["time"].toString(),
               QStringLiteral("10:01, 1/2/2026"));
      QCOMPARE(body["messages"][0]["text"].toString(), "hi from " + name);
    }

    run({Kind::Messages, 10, false, QStringLiteral("Nobody")});
    QTRY_COMPARE_WITH_TIMEOUT(status, 404, 15000);
    run({Kind::Chats, 10, false, {}}); // and it is free again afterwards
    QTRY_COMPARE_WITH_TIMEOUT(status, 200, 15000);
  }

  // The shared selectors against a page shaped like WhatsApp Web's.
  void pageCheckFindsWhatIsMissing() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    const char *html = R"HTML(<div id="side"><input aria-label="Search">
<div id="pane-side"><div role="row"><span title="Ana">Ana</span></div></div></div>
<div id="main"><header>
<span data-testid="conversation-info-header-chat-title">Ana</span></header>
<div role="row"><div data-pre-plain-text="[1] Ana: "><span class="selectable-text">hi</span></div></div>
<footer><div role="textbox" contenteditable="true">draft</div>
<button><span data-icon="wds-ic-send-filled">s</span></button></footer></div>)HTML";
    page.setHtml(QString::fromUtf8(html));
    QVERIFY(loaded.wait(15000));
    const auto check = [&](const QString &change) {
      QString json;
      page.runJavaScript(change + QLatin1Char(';') + WaSelectors::checkScript(),
                         [&](const QVariant &v) { json = v.toString(); });
      [&] { QTRY_VERIFY_WITH_TIMEOUT(!json.isEmpty(), 15000); }();
      QStringList out;
      const auto missing =
          QJsonDocument::fromJson(json.toUtf8()).object()["missing"].toArray();
      for (const QJsonValue &v : missing)
        out << v.toString();
      return out;
    };
    QCOMPARE(check(QString()), QStringList());
    // What WhatsApp did in December 2026, and an icon rename like an older one.
    QCOMPARE(check("document.querySelector('[data-testid]').removeAttribute('data-testid')"),
             QStringList{"chat title"});
    QCOMPARE(check("document.querySelector('[data-icon]').remove()"),
             (QStringList{"chat title", "send button"}));
    // A channel has no message box at all, and that is fine.
    QCOMPARE(check("document.querySelector('footer').innerHTML=''"),
             QStringList{"chat title"});
  }

  // What the user accepted is what goes out: the right chat, that text alone.
  void anAcceptedMessageIsSentAloneOrNotAtAll() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QWebEngineView view; // elements have no size without one
    view.setPage(&page);
    view.resize(800, 600);
    view.show();
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    // A served address: sessionStorage does not exist on a blank one.
    const char *html = R"HTML(<div id="side"><input aria-label="Search">
<div id="pane-side"><div role="row"><span title="Ana Two">Ana Two</span></div>
<div role="row"><span title="Ana">Ana</span></div></div></div><div id="main"></div>
<script>
window.sent=[]; window.results=[]; window.draft='';
window.__whatlyBridge={scheduledMessageResult:function(i,ok,e){results.push(i+'|'+ok+'|'+e);}};
function show(n){document.querySelector('#main').innerHTML=
  '<header><span data-testid="conversation-info-header-chat-title">'+n+'</span></header><footer><div role="textbox" contenteditable="true" data-tab="10">'+
  draft+'</div><button><span data-icon="wds-ic-send-filled">s</span></button></footer>';
 document.querySelector('footer button').addEventListener('click',function(){
  var b=document.querySelector('footer [role=textbox]'); sent.push(n+':'+b.innerText.trim()); b.textContent='';});}
// Another chat stays open for a while after the click.
document.querySelectorAll('[role=row]').forEach(function(r){r.addEventListener('click',function(){
 setTimeout(function(){show(r.querySelector('span').title);},2500);});});
</script>)HTML";
    page.setHtml(QString::fromUtf8(html), QUrl("https://example.org/"));
    QVERIFY(loaded.wait(15000));
    page.runJavaScript(MainWindow::nameSenderScriptSource());
    const auto send = [&](const QString &draft, const QString &id,
                          const QString &text = QStringLiteral("hello")) {
      page.runJavaScript(QStringLiteral(
          "draft='%1';sent=[];results=[];show('Ana Two');"
          "sessionStorage.setItem('whatlyNameJob',JSON.stringify({kind:'name',"
          "query:'Ana',text:'%3',id:'%2',exact:true,deadline:Date.now()+12000}))")
                             .arg(draft, id, text));
      // Shared: a poll can answer after the wait is over.
      const auto out = std::make_shared<QString>();
      [&] {
        QTRY_VERIFY_WITH_TIMEOUT(
            (page.runJavaScript(
                 QStringLiteral("results.length?JSON.stringify([sent,results]):''"),
                 [out](const QVariant &v) { *out = v.toString(); }),
             !out->isEmpty()),
            20000);
      }();
      return *out;
    };
    QCOMPARE(send(QString(), "p1"),
             QStringLiteral(R"([["Ana:hello"],["p1|true|"]])"));
    QCOMPARE(send("half written", "p2"),
             QStringLiteral(R"([[],["p2|false|draft"]])"));
    const QString lines = QStringLiteral("one\\n\\n- two");
    QCOMPARE(send(QString(), "p3", lines),
             QStringLiteral(R"([["Ana:one\n\n- two"],["p3|true|"]])"));
    // An editor that takes the paste and puts it all in one line.
    page.runJavaScript(QStringLiteral(
        "document.addEventListener('paste',function(e){e.preventDefault();"
        "e.target.textContent=e.clipboardData.getData('text/plain')"
        ".replace(/\\n/g,'');})"));
    QCOMPARE(send(QString(), "p4", lines),
             QStringLiteral("[[],[\"p4|false|the line breaks were lost, so it was "
                            "not sent\"]]"));
  }

  // Sent, never opened and "cannot tell" have to come back as three things.
  void aScheduledSendSaysWhatHappened() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QWebEngineView view;
    view.setPage(&page);
    view.resize(800, 600);
    view.show();
    const auto run = [&](const QString &onClick, bool chat, int deadlineMs) {
      QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
      page.setHtml(QStringLiteral(
          "<div id='main'>%1</div><script>window.results=[];window.clicks=0;"
          "window.__whatlyBridge={scheduledMessageResult:function(i,ok,e){"
          "results.push(i+'|'+ok+'|'+e);}};"
          "sessionStorage.setItem('whatlyScheduledJob',JSON.stringify({id:'s1',"
          "text:'hola',deadline:Date.now()+%2}));"
          "var b=document.querySelector('button');if(b)b.onclick=function(){"
          "clicks++;window.kept=sessionStorage.getItem('whatlyScheduledJob');"
          "var c=document.querySelector('[role=textbox]');%3};</script>")
                       .arg(chat ? "<footer><div role='textbox' data-tab='10' "
                                   "contenteditable='true'>hola</div><button>"
                                   "<span data-icon='wds-ic-send-filled'>s</span>"
                                   "</button></footer>"
                                 : "")
                       .arg(deadlineMs)
                       .arg(onClick),
                   QUrl("https://example.org/"));
      [&] { QVERIFY(loaded.wait(15000)); }();
      page.runJavaScript(ScheduledMessages::senderScriptSource());
      const auto out = std::make_shared<QString>();
      [&] {
        QTRY_VERIFY_WITH_TIMEOUT(
            (page.runJavaScript(
                 QStringLiteral("results.length?JSON.stringify([results,clicks,"
                                "window.kept||null]):''"),
                 [out](const QVariant &v) { *out = v.toString(); }),
             !out->isEmpty()),
            20000);
      }();
      return *out;
    };
    // Raw strings stay out of the macros: moc cannot parse them there.
    const QString sent = QStringLiteral("[[\"s1|true|\"],1,null]");
    const QString notOpened = QStringLiteral("[[\"s1|false|%1\"],0,null]")
                                  .arg(ScheduledMessages::kNotOpened);
    const QString first = run("c.textContent=''", true, 9000);
    QCOMPARE(first, sent);
    const QString second = run(QString(), false, 500);
    QCOMPARE(second, notOpened);
    const QString third = run(QString(), true, 9000);
    QVERIFY2(third.startsWith("[[\"s1|false|Send was pressed"), qPrintable(third));
    QVERIFY2(third.endsWith("],1,null]"), qPrintable(third));
  }

  // The windows that list chats hide on this, so it has to come every time.
  void lockingIsAnnounced() {
    Lock lock;
    QSignalSpy locked(&lock, &Lock::locked);
    lock.lock_app();
    QVERIFY(lock.getIsLocked());
    QCOMPARE(locked.count(), 1);
  }

  // A made-up WhatsApp: four messages that arrive in two goes, one with a file.
  static QString fakeStore() {
    return QStringLiteral(
        "<script>var opened=[];var M=function(id,t,me,type,x){return Object.assign("
        "{id:{_serialized:id,fromMe:me},t:t,type:type},x)};"
        "var older=[M('m1',100,false,'chat',{body:'hi'}),M('m2',200,true,'image',"
        "{caption:'look',directPath:'/p',mediaKey:'k',mimetype:'image/png',size:3})];"
        "var ana=[M('n0',250,false,'gp2',{}),M('m3',300,true,'chat',{body:'bye'})];"
        "var bob=[M('b1',100,false,'chat',{body:'x'})];"
        "var C=function(id,name,ms,x){return Object.assign({id:{_serialized:id,"
        "server:id.split('@')[1]},formattedTitle:name,t:1,"
        "msgs:{getModelsArray:function(){return ms}}},x)};"
        "var A=C('1@c.us','Ana',ana),chats=[A,C('2@c.us','Bob',bob),"
        "C('3@g.us','Team',[M('g1',100,true,'chat',{body:'x'})]),"
        "C('4@c.us','Hidden',[M('h1',100,true,'chat',{body:'x'})],{isLocked:true}),"
        "C('5@c.us','Me',[M('s1',100,true,'chat',{body:'x'})])];"
        "var mods={WAWebChatCollection:{ChatCollection:{getModelsArray:"
        "function(){return chats}}},WAWebUserPrefsMeUser:{getMaybeMePnUser:"
        "function(){return {_serialized:'5@c.us'}},getMaybeMeLidUser:function(){}},"
        "WAWebCmd:{Cmd:{openChatBottom:function(o){opened.push(o.chat.formattedTitle)}}},"
        "WAWebChatLoadMessages:{loadEarlierMsgs:function(o){var got=o.chat===A?"
        "older.splice(0):[];ana.unshift.apply(ana,got);return Promise.resolve(got)}},"
        "WAWebDownloadManager:{downloadManager:{downloadAndMaybeDecrypt:"
        "function(){return Promise.resolve(new Uint8Array([1,2,3]).buffer)}}}};"
        "function require(m){return mods[m]}</script>");
  }

  void olderMessagesAreReadInPages() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    page.setHtml(fakeStore());
    QVERIFY(loaded.wait(15000));
    ChatReader reader;
    int status = 0;
    QJsonObject body;
    const auto run = [&](const QString &chat, int limit, qint64 before) {
      status = 0;
      reader.read(&page,
                  {LocalApi::ReadCommand::Kind::Messages, limit, false, chat, before},
                  [&](int s, const QByteArray &json) {
                    status = s;
                    body = QJsonDocument::fromJson(json).object();
                  });
      [&] { QTRY_VERIFY_WITH_TIMEOUT(status != 0, 15000); }();
    };
    run(QStringLiteral("Ana"), 1, 1000);
    QCOMPARE(status, 200);
    QCOMPARE(body["messages"].toArray().size(), 1);
    QCOMPARE(body["messages"][0]["text"].toString(), QStringLiteral("bye"));
    QCOMPARE(body["messages"][0]["from"].toString(), QStringLiteral("me"));
    QVERIFY(body["more"].toBool());
    // On from the oldest one: these were not loaded at first.
    run(QStringLiteral("Ana"), 5, body["messages"][0]["t"].toInteger());
    QCOMPARE(body["messages"].toArray().size(), 2);
    QCOMPARE(body["messages"][0]["text"].toString(), QStringLiteral("hi"));
    QCOMPARE(body["messages"][0]["from"].toString(), QStringLiteral("Ana"));
    QCOMPARE(body["messages"][1]["text"].toString(), QStringLiteral("look"));
    QVERIFY(!body["more"].toBool());
    run(QStringLiteral("Ana"), 5, 100);
    QCOMPARE(status, 200);
    QVERIFY(body["messages"].toArray().isEmpty() && !body["more"].toBool());
    for (const QString &name : {QStringLiteral("Nobody"), QStringLiteral("Hidden")}) {
      run(name, 5, 1000);
      QCOMPARE(status, 404);
    }
    // No chat was opened for any of it.
    QCOMPARE(ask(&page, QStringLiteral("String(opened.length)")), QStringLiteral("0"));
  }

  static QByteArray contents(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
  }

  static QString ask(QWebEnginePage *page, const QString &js) {
    const auto out = std::make_shared<QString>();
    const auto done = std::make_shared<bool>(false);
    page->runJavaScript(js, [out, done](const QVariant &v) {
      *out = v.toString();
      *done = true;
    });
    [&] { QTRY_VERIFY_WITH_TIMEOUT(*done, 15000); }();
    return *out;
  }

  void typingIsTimedButNotRecorded() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QWebEngineView view;
    view.setPage(&page);
    view.resize(300, 200);
    view.show();
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    page.setHtml("<div id=box contenteditable>x</div><p id=out>y</p>",
                 QUrl("https://web.whatsapp.com/"));
    QVERIFY(loaded.wait(15000));
    QCOMPARE(ask(&page, Diagnostics::readbackScript()), QString());
    page.runJavaScript(TypingProbe::script());
    page.runJavaScript(TypingProbe::script()); // twice is once
    const QString type = QStringLiteral(
        "var k=function(id,o){document.getElementById(id).dispatchEvent("
        "new KeyboardEvent('keydown',Object.assign({bubbles:true},o)))};"
        "k('box',{key:'q'});k('box',{key:'Backspace'});k('box',{key:'Shift'});"
        "k('box',{key:'c',ctrlKey:true});k('out',{key:'q'});''");
    ask(&page, type);
    QTRY_VERIFY_WITH_TIMEOUT(
        !ask(&page, TypingProbe::readbackScript()).isEmpty(), 15000);
    QTest::qWait(200);
    const QString both = ask(&page, Diagnostics::readbackScript());
    const QJsonObject o = QJsonDocument::fromJson(both.toUtf8()).object();
    QVERIFY(o.value("scroll").isNull());
    QCOMPARE(o.value("typing").toObject().value("keys").toInt(), 2);
    QVERIFY2(!both.contains('q') && !both.contains("Backspace"), qPrintable(both));
    ask(&page, TypingProbe::stopScript() + type);
    QTest::qWait(300);
    QVERIFY(ask(&page, TypingProbe::readbackScript()).contains("\"keys\":2"));
  }

  void aVideoThatCannotPlayIsHandedOver_data() {
    QTest::addColumn<bool>("codec");
    QTest::newRow("the engine has no codec") << false;
    QTest::newRow("this one fails to play") << true;
  }
  void aVideoThatCannotPlayIsHandedOver() {
    QFETCH(bool, codec);
    QStandardPaths::setTestModeEnabled(true);
    QWebEngineProfile profile;
    WebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    page.setHtml(
        fakeStore() +
            "<script>HTMLMediaElement.prototype.canPlayType=function(){return " +
            (codec ? "'probably'" : "''") +
            "};bob.push(M('false_34600@c.us_V',5,false,'video',{directPath:'/p',"
            "mediaKey:'k',mimetype:'video/mp4',size:3}));</script>"
            "<div data-id=b1><i id=text>x</i></div>"
            "<div data-id='false_34600@c.us_V'><i id=play>x</i></div><video id=v></video>",
        QUrl("https://web.whatsapp.com/"));
    QVERIFY(loaded.wait(15000));
    const QString there =
        QStringLiteral("String(!!document.getElementById('whatly-open-video'))");
    const QString fail = QStringLiteral(
        "var v=document.getElementById('v');Object.defineProperty(v,'error',"
        "{value:{code:4},configurable:true});v.dispatchEvent(new Event('error'));");
    ask(&page, "document.getElementById('text').click();" + fail + "''");
    QCOMPARE(ask(&page, there), QStringLiteral("false"));
    ask(&page, "document.getElementById('play').click();''");
    QCOMPARE(ask(&page, there), codec ? QStringLiteral("false") : QStringLiteral("true"));
    if (codec)
      ask(&page, fail + "''");
    QCOMPARE(ask(&page, there), QStringLiteral("true"));

    QSignalSpy ready(&page, &WebEnginePage::videoReady);
    ask(&page, "document.querySelector('#whatly-open-video button').click();''");
    QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 15000);
    const QString path = ready.first().first().toString();
    QVERIFY(path.endsWith(".mp4"));
    QCOMPARE(contents(path), QByteArray("\x01\x02\x03"));
    QTRY_COMPARE(ask(&page, there), QStringLiteral("false"));
    QVERIFY(!DebugLog::recent().contains("34600"));
    MediaFetch::removeSavedVideos();
    QStandardPaths::setTestModeEnabled(false);
  }

  // A file of the right size, which is not a model.
  static bool placeModel() {
    const Speech::Model m = Speech::models().first();
    QFile f(Speech::modelPath(m.id));
    return QDir().mkpath(QFileInfo(f).path()) && f.open(QIODevice::WriteOnly) &&
           f.resize(m.file.size);
  }

  void voiceNotesHaveAButton() {
    if (!Speech::supported())
      QSKIP("not in this build or not on this processor");
    QStandardPaths::setTestModeEnabled(true);
    const QString given = qEnvironmentVariable("WHATLY_SPEECH_MODEL");
    QByteArray wav = contents(qEnvironmentVariable("WHATLY_SPEECH_WAV"));
    const bool real = !given.isEmpty() && !wav.isEmpty();
    if (real) {
      const QString path = Speech::modelPath(Speech::models().first().id);
      QVERIFY(QDir().mkpath(QFileInfo(path).path()));
      QFile::remove(path);
      QVERIFY(QFile::copy(given, path));
    } else {
      QVERIFY(placeModel());
      // One second in stereo at 48 kHz, half way up on one side only.
      wav = QByteArray::fromHex("5249464624ee020057415645666d7420100000000100020080"
                                "bb000000ee02000400100064617461" "00ee0200");
      for (int i = 0; i < 48000; ++i)
        wav += QByteArray::fromHex("00400000");
    }
    Speech::setEnabled(true);
    QWebEngineProfile profile;
    WebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    page.setHtml(
        fakeStore() +
            "<div id=main><div data-id=b1>x</div><div data-id=V1>note</div>"
            "<div data-id=LATE>note</div><div data-id=V3>note</div></div><script>"
            "var ptt=function(id,s){var m=M(id,5,false,'ptt',{directPath:'/p',"
            "mediaKey:'k',size:3,duration:s});m.id={id:id,fromMe:false};return m};"
            "bob.push(ptt('V1',1),ptt('V3',7200));</script>",
        QUrl("https://web.whatsapp.com/"));
    QVERIFY(loaded.wait(15000));
    // By hand: setHtml() has a limit of 2 MB.
    ask(&page, "var W=Uint8Array.from(atob('" + QString::fromLatin1(wav.toBase64()) +
                   "'),function(c){return c.charCodeAt(0)});"
                   "mods.WAWebDownloadManager.downloadManager.downloadAndMaybeDecrypt="
                   "function(){return Promise.resolve(W.buffer.slice(0))};''");
    const QString ids = QStringLiteral(
        "[].map.call(document.querySelectorAll('.whatly-voice button'),"
        "function(b){return b.closest('[data-id]').getAttribute('data-id')}).join()");
    QTRY_COMPARE_WITH_TIMEOUT(ask(&page, ids), QStringLiteral("V1,V3"), 15000);
    // One whose message was not loaded at first.
    ask(&page, "bob.push(ptt('LATE',1));document.getElementById('main')."
               "append(document.createElement('p'));''");
    QTRY_COMPARE_WITH_TIMEOUT(ask(&page, ids), QStringLiteral("V1,LATE,V3"), 15000);

    // What reaches the recogniser: 16 kHz, one channel, both sides mixed.
    if (!real) {
      ask(&page, VoiceNotes::audioScript("V1") + "''");
      QString audio;
      for (int i = 0; i < 100 && audio.isEmpty(); ++i) { // it is given only once
        QTest::qWait(100);
        audio = ask(&page, VoiceNotes::takeAudioScript());
      }
      const QByteArray pcm = QByteArray::fromBase64(audio.toLatin1());
      QVERIFY2(qAbs(pcm.size() - 32000) < 100, qPrintable(audio.left(40)));
      const int middle = qFromLittleEndian<qint16>(pcm.constData() + 16000);
      QVERIFY2(qAbs(middle - 8192) < 100, qPrintable(QString::number(middle)));
    }

    const auto said = [&](const char *id) {
      return ask(&page, QStringLiteral("document.querySelector('[data-id=%1] "
                                       ".whatly-voice').textContent").arg(id));
    };
    ask(&page, "document.querySelectorAll('.whatly-voice button')[2].click();"
               "document.querySelector('.whatly-voice button').click();''");
    QTRY_VERIFY_WITH_TIMEOUT(said("V3").contains("30"), 15000);
    if (real)
      QTRY_VERIFY_WITH_TIMEOUT(said("V1").contains("your country"), 60000);
    else
      QTRY_VERIFY_WITH_TIMEOUT(said("V1").contains("could not be"), 15000);
    QVERIFY(!DebugLog::recent().contains("WHATLY_TRANSCRIBE"));

    // Marks in the text are not markup.
    ask(&page, VoiceNotes::showScript("LATE", "text", "<b>\"'</b>") + "''");
    QCOMPARE(said("LATE"), QStringLiteral("<b>\"'</b>"));

    Speech::setEnabled(false);
    page.applyVoiceNotes();
    QTRY_COMPARE(ask(&page, "String(document.querySelectorAll('.whatly-voice').length)"),
                 QStringLiteral("0"));
    Speech::removeModel(Speech::models().first().id);
    QStandardPaths::setTestModeEnabled(false);
  }

  static bool putChat(const QString &dir, const QByteArray &id, const QByteArray &json) {
    QDir().mkpath(dir);
    QFile a(dir + "/chat.json"), b(dir + "/whatly-export.json");
    return a.open(QIODevice::WriteOnly) && a.write(json) == json.size() &&
           b.open(QIODevice::WriteOnly) && b.write("{\"chat\":\"" + id + "\"}") > 0;
  }

  void exportedChatsAreSearchedTogether() {
    QTemporaryDir dir;
    QVERIFY(putChat(dir.filePath("Ana"), "1@c.us",
                    R"([{"id":"a","t":100,"sender":"Ana","direction":"in","type":"text",)"
                    R"("text":"Mañana comemos en el CAFÉ de siempre"},)"
                    R"({"id":"b","t":300,"sender":"","direction":"out","type":"text",)"
                    R"("text":"El café, de acuerdo"}])"));
    QVERIFY(putChat(dir.filePath("Bob"), "2@c.us",
                    R"([{"id":"c","t":200,"sender":"Bob","direction":"in","type":"text",)"
                    R"("text":"Un cafe rápido"}])"));
    QVERIFY(putChat(dir.filePath("Broken"), "3@c.us", "[{"));
    std::atomic<bool> stop{false};
    const auto chats = ChatSearch::load(dir.path(), stop);
    QCOMPARE(chats.size(), 2);
    const auto found = [&](const QString &q, int chat = -1, qint64 since = 0) {
      QString ids;
      for (const auto &h : ChatSearch::find(chats, q, chat, since))
        ids += chats[h.chat].messages[h.message].id;
      return ids;
    };
    QCOMPARE(found("cafe"), QStringLiteral("bca")); // the newest first
    QCOMPARE(found("  CAFÉ  "), QStringLiteral("bca"));
    QCOMPARE(found("siempre manana"), QStringLiteral("a")); // in any order
    QCOMPARE(found("\"siempre manana\""), QString());
    QCOMPARE(found("cafe", 1), QStringLiteral("c"));
    QCOMPARE(found("cafe", -1, 200), QStringLiteral("bc"));
    QCOMPARE(found("cafe bob"), QStringLiteral("c")); // who said it counts
    QCOMPARE(found("   "), QString());
    const QString far = QString(400, 'x') + " aguja " + QString(400, 'y');
    QVERIFY(ChatSearch::excerpt(far, "aguja").contains("aguja"));
    stop = true;
    QVERIFY(ChatSearch::load(dir.path(), stop).isEmpty());

    QSettings &s = SettingsManager::instance().settings();
    const QVariant before = s.value("export/dir");
    s.setValue("export/dir", dir.path());
    ChatSearchDialog d;
    s.setValue("export/dir", before);
    auto *query = d.findChild<QLineEdit *>("searchQuery");
    auto *list = d.findChild<QTreeWidget *>("searchResults");
    QTRY_COMPARE(d.findChild<QComboBox *>("searchChat")->count(), 3);
    query->setText("cafe");
    QTRY_COMPARE(list->topLevelItemCount(), 3);
    QVERIFY(d.findChild<QPlainTextEdit *>("searchContext")->toPlainText()
                .contains("siempre")); // the message before
    QSignalSpy open(&d, &ChatSearchDialog::openChat);
    emit list->itemActivated(list->topLevelItem(0), 0);
    QCOMPARE(open.count(), 1);
    QCOMPARE(open.first().at(1).toString(), QStringLiteral("1@c.us"));
    query->setText("nothing like it");
    QTRY_COMPARE(list->topLevelItemCount(), 0);
  }

  void settingsAreMirroredRightToLeft() {
    qApp->setLayoutDirection(Qt::RightToLeft);
    const auto reset =
        qScopeGuard([] { qApp->setLayoutDirection(Qt::LeftToRight); });
    SettingsWidget settings(nullptr, 0, QString(), QString());
    int closed = 0;
    const auto buttons = settings.findChildren<QToolButton *>();
    for (QToolButton *b : buttons) {
      QVERIFY(b->arrowType() != Qt::RightArrow); // it would point outwards
      closed += b->arrowType() == Qt::LeftArrow;
    }
    QVERIFY(closed > 0);
  }

  void anUnreviewedLanguageSaysSo() {
    SettingsWidget settings(nullptr, 0, QString(), QString());
    auto *box = settings.findChild<QComboBox *>("languageComboBox");
    auto *note = settings.findChild<QLabel *>("languageNote");
    QVERIFY(note);
    const auto shown = [&](const char *code) {
      const int i = box->findData(QString::fromLatin1(code));
      const QSignalBlocker quiet(&settings);
      if (i >= 0)
        box->setCurrentIndex(i);
      return i >= 0 && note->isVisibleTo(note->parentWidget());
    };
    for (const char *code : {"ja_JP", "it_IT"}) // this program carries none
      if (box->findData(QString::fromLatin1(code)) < 0)
        box->addItem(QString::fromLatin1(code), QString::fromLatin1(code));
    const QVariant before = SettingsManager::instance().settings().value("language");
    QVERIFY(shown("ja_JP"));
    QVERIFY(!shown("it_IT"));
    QVERIFY(!shown("en"));
    SettingsManager::instance().settings().setValue("language", before);
  }

  void theSpeechModelIsChosenInSettings() {
    if (!Speech::supported())
      QSKIP("not in this build or not on this processor");
    QStandardPaths::setTestModeEnabled(true);
    {
      SpeechSettings s;
      QVERIFY(!s.findChild<QCheckBox *>("speechEnabled")->isEnabled());
      QVERIFY(s.findChild<QPushButton *>("speechDownload")->isVisibleTo(&s));
      QVERIFY(!s.findChild<QPushButton *>("speechRemove")->isVisibleTo(&s));
    }
    QVERIFY(placeModel());
    SpeechSettings s;
    QSignalSpy changed(&s, &SpeechSettings::changed);
    auto *enabled = s.findChild<QCheckBox *>("speechEnabled");
    auto *remove = s.findChild<QPushButton *>("speechRemove");
    QVERIFY(enabled->isEnabled() && !enabled->isChecked());
    enabled->click();
    QVERIFY(Speech::isEnabled());
    QVERIFY(remove->isVisibleTo(&s));
    remove->click();
    QCOMPARE(changed.count(), 2);
    QVERIFY(!Speech::isEnabled() && !enabled->isChecked() && !enabled->isEnabled());
    Speech::setEnabled(false);
    QStandardPaths::setTestModeEnabled(false);
  }

  void severalChatsAreExportedAndAddedTo() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    page.setHtml(fakeStore());
    QVERIFY(loaded.wait(15000));
    QTemporaryDir dir;
    QVERIFY(QDir(dir.path()).mkdir("Bob")); // somebody else's folder
    BulkExporter e(&page);
    QSignalSpy finished(&e, &BulkExporter::finished);
    QSignalSpy chat(&e, &BulkExporter::chatDone);
    BulkExporter::Options o;
    o.dir = dir.path();
    e.start({{"1@c.us", "Ana"}, {"2@c.us", "Bob"}, {"9@c.us", "Gone"}}, o);
    QVERIFY(finished.wait(30000));
    QCOMPARE(chat.size(), 3);
    QCOMPARE(chat.at(0).at(1).toInt(), 3);
    QCOMPARE(chat.at(0).at(2).toString(), QString());
    QVERIFY(!chat.at(2).at(2).toString().isEmpty());
    const QString ana = dir.filePath("Ana");
    const QByteArray txt = contents(ana + "/chat.txt");
    QVERIFY2(txt.contains("Ana: hi") && txt.contains("You: bye"), txt.constData());
    QVERIFY(txt.indexOf("hi") < txt.indexOf("look"));
    const QStringList media = QDir(ana + "/media").entryList(QDir::Files);
    QCOMPARE(media.size(), 1);
    QCOMPARE(contents(ana + "/media/" + media.first()), QByteArray("\x01\x02\x03"));
    QVERIFY(QDir(dir.filePath("Bob")).isEmpty());
    QVERIFY(QFile::exists(dir.filePath("Bob (2)/chat.txt")));

    // Again: one new message, and WhatsApp has forgotten the first ones.
    const auto change = std::make_shared<bool>(false);
    page.runJavaScript("ana.splice(0,3);ana.push(M('m4',400,false,'chat',"
                       "{body:'new'}));true",
                       [change](const QVariant &) { *change = true; });
    QTRY_VERIFY(*change);
    chat.clear();
    o.onlyNew = false;
    e.start({{"1@c.us", "Ana"}}, o);
    QVERIFY(finished.wait(30000));
    QCOMPARE(chat.at(0).at(1).toInt(), 1);
    const QByteArray again = contents(ana + "/chat.txt");
    QVERIFY(again.contains("Ana: hi") && again.contains("Ana: new"));
    QCOMPARE(again.count("You: bye"), 1);

    // A damaged export is not written over.
    QFile broken(ana + "/chat.json");
    QVERIFY(broken.open(QIODevice::WriteOnly));
    broken.write("oops");
    broken.close();
    chat.clear();
    e.start({{"1@c.us", "Ana"}}, o);
    QTRY_COMPARE(chat.size(), 1);
    QVERIFY(!chat.at(0).at(2).toString().isEmpty());
    QCOMPARE(contents(ana + "/chat.json"), QByteArray("oops"));
  }

  void chatsThatOweAReply() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    page.setHtml(fakeStore());
    QVERIFY(loaded.wait(15000));
    SettingsManager::instance().settings().remove("awaiting/groups");
    AwaitingReplyDialog d(&page);
    d.show();
    auto *list = d.findChild<QTreeWidget *>();
    QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, 15000);
    QCOMPARE(list->topLevelItem(0)->text(0), QStringLiteral("Ana"));
    d.findChild<QCheckBox *>()->setChecked(true);
    QCOMPARE(list->topLevelItemCount(), 2);
    list->setCurrentItem(list->topLevelItem(0));
    QSignalSpy open(&d, &AwaitingReplyDialog::openChat);
    QSignalSpy remind(&d, &AwaitingReplyDialog::remind);
    d.findChild<QPushButton *>("open")->click();
    d.findChild<QPushButton *>("remind")->click();
    QCOMPARE(open.count(), 1);
    QCOMPARE(remind.count(), 1);
    SettingsManager::instance().settings().remove("awaiting/groups");
  }

  // The controls a screen reader would announce with a value and no name.
  static QStringList nameless(QWidget *top) {
    Accessibility::nameControls(top);
    QStringList out;
    const QList<QWidget *> all = top->findChildren<QWidget *>();
    for (QWidget *w : all) {
      if (!Accessibility::hasName(w))
        out << QStringLiteral("%1 %2").arg(w->metaObject()->className(),
                                           w->objectName());
    }
    return out;
  }

  void everyControlHasAName() {
    SettingsWidget settings(nullptr, 0, QString(), QString());
    QStringList missing = nameless(&settings);
    QCOMPARE(settings.findChild<QWidget *>("themeComboBox")->accessibleName(),
             QStringLiteral("Display theme"));
    QCOMPARE(settings.findChild<QWidget *>("zoomPlusMaximized")->accessibleName(),
             QStringLiteral("Zoom factor when maximized/fullscreen: Zoom In"));

    // Tab: the search box, then each section's header before what is in it.
    QList<QWidget *> chain;
    for (QWidget *w = settings.nextInFocusChain(); w != &settings;
         w = w->nextInFocusChain())
      if (w->focusPolicy() & Qt::TabFocus)
        chain << w;
    const auto position = [&](const char *name) {
      return chain.indexOf(settings.findChild<QWidget *>(name));
    };
    QVERIFY(position("settingsSearchBox") < position("themeComboBox"));
    int headers = 0;
    for (int i = 0; i < chain.size(); ++i) {
      auto *header = qobject_cast<QToolButton *>(chain[i]);
      if (!header || !header->isCheckable() || header->arrowType() == Qt::NoArrow)
        continue;
      ++headers;
      for (const QWidget *w : header->parentWidget()->findChildren<QWidget *>())
        QVERIFY(w == header || !chain.contains(w) || chain.indexOf(w) > i);
    }
    QVERIFY(headers > 3);

    About about;
    AutomaticTheme theme;
    CommandPalette palette({{"One", [] {}}});
    DownloadManagerWidget downloads;
    ImageAnnotatorDialog image(QImage(20, 20, QImage::Format_RGB32));
    Lock lock;
    MediaTestDialog media;
    MessageProposalDialog proposal("Work", "Ana", "hi");
    PermissionDialog permissions;
    QuickCompose compose;
    RateApp rate;
    ScheduledMessages scheduled;
    ScheduledMessagesDialog schedule(&scheduled);
    SetupWizard wizard;
    UnreadInboxDialog unread([] { return QList<UnreadInboxDialog::Source>(); });
    for (QWidget *w : std::initializer_list<QWidget *>{
             &about, &theme, &palette, &downloads, &image, &lock, &media, &proposal,
             &permissions, &compose, &rate, &schedule, &wizard, &unread})
      for (const QString &n : nameless(w))
        missing << w->metaObject()->className() + QStringLiteral(" ") + n;
    QVERIFY2(missing.isEmpty(), qPrintable(missing.join('\n')));
  }

  void everyAccountsUnreadInOneList() {
    QWebEngineProfile profile;
    QWebEnginePage work(&profile);
    QSignalSpy loaded(&work, &QWebEnginePage::loadFinished);
    work.setHtml(fakeStore() +
                 "<script>chats[0].unreadCount=2;chats[0].t=50;"
                 "chats[1].unreadCount=-1;chats[1].t=90;chats[1].muteExpiration=-1;"
                 "chats[3].unreadCount=5;"  // locked
                 "chats[2].unreadCount=1;chats[2].archive=true;"
                 "mods.WAWebUpdateUnreadChatAction={sendSeen:function(o){"
                 "o.chat.unreadCount=0}};</script>");
    QVERIFY(loaded.wait(15000));
    UnreadInboxDialog d([&] {
      return QList<UnreadInboxDialog::Source>{
          {"w", "Work", &work, {}}, {"h", "Home", nullptr, {{"Mum", 3}}}};
    });
    d.show();
    auto *list = d.findChild<QTreeWidget *>();
    auto *search = d.findChild<QLineEdit *>();
    auto *account = d.findChild<QComboBox *>();
    auto *read = d.findChild<QPushButton *>("read");
    QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 3, 15000);
    QVERIFY(list->topLevelItem(0)->text(0).startsWith("Bob"));
    QCOMPARE(list->topLevelItem(1)->text(0), QStringLiteral("Ana"));
    QCOMPARE(list->topLevelItem(1)->text(2), QStringLiteral("2"));
    QCOMPARE(list->topLevelItem(2)->text(1), QStringLiteral("Home"));

    account->setCurrentIndex(account->findData("h"));
    QCOMPARE(list->topLevelItemCount(), 1);
    QVERIFY(!read->isEnabled()); // that account has no page to do it
    account->setCurrentIndex(0);
    search->setText("an");
    QCOMPARE(list->topLevelItemCount(), 1);

    QSignalSpy open(&d, &UnreadInboxDialog::openChat);
    QSignalSpy remind(&d, &UnreadInboxDialog::remind);
    d.findChild<QPushButton *>("open")->click();
    d.findChild<QPushButton *>("remind")->click();
    QCOMPARE(open.value(0), (QVariantList{"w", "Ana", "1@c.us"}));
    QCOMPARE(remind.value(0), (QVariantList{"w", "Ana"}));
    read->click();
    QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 0, 15000);
    search->clear();
    QCOMPARE(list->topLevelItemCount(), 2);
  }

  void eachNewMessageIsReportedOnce() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    page.setHtml(fakeStore() +
                 "<script>var hear,got=[],now=Date.now()/1000+5;"
                 "mods.WAWebMsgCollection={MsgCollection:{on:function(e,f){hear=f}}};"
                 "mods.WAWebChatCollection.ChatCollection.get=function(id){"
                 "return chats.filter(function(c){return c.id._serialized===id})[0]};"
                 "window.__whatlyBridge={messageArrived:function(j){"
                 "got.push(JSON.parse(j))}};"
                 "function say(id,chat,x){hear(Object.assign({id:{id:id,remote:chat,"
                 "fromMe:false},t:now,type:'chat',body:'hi',notifyName:'Eve'},x))}"
                 "</script>");
    QVERIFY(loaded.wait(15000));
    const auto out = std::make_shared<QString>();
    page.runJavaScript(
        MessageEvents::startScript("Work \"1\"") + MessageEvents::startScript("Work") +
            "say('a','1@c.us');say('a','1@c.us');"          // once
            "say('b','3@g.us',{type:'image',body:'thumb',caption:'look'});"
            "say('c','1@c.us',{t:100});"                   // scrolled back
            "say('d','4@c.us');"                           // locked
            "say('e','1@c.us',{id:{id:'e',remote:'1@c.us',fromMe:true}});"
            "say('f','1@c.us',{type:'gp2'});" +
            MessageEvents::stopScript() +
            "say('g','1@c.us');JSON.stringify(got.map(function(m){return "
            "[m.account,m.chat,m.chatId,m.group,m.from,m.id,m.type,m.text]}))",
        [out](const QVariant &v) { *out = v.toString(); });
    QTRY_VERIFY_WITH_TIMEOUT(!out->isEmpty(), 15000);
    QCOMPARE(*out, QStringLiteral(
                       "[[\"Work\",\"Ana\",\"1@c.us\",false,\"Eve\",\"a\",\"chat\",\"hi\"],"
                       "[\"Work\",\"Team\",\"3@g.us\",true,\"Eve\",\"b\",\"image\",\"look\"]]"));
  }

  void anOldChatOpensWithoutItsRow() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    page.setHtml(fakeStore() + "<div id=pane-side></div>");
    QVERIFY(loaded.wait(15000));
    const auto out = std::make_shared<QString>();
    page.runJavaScript(ChatNav::openChatByNameScript("Bob") + ";opened.join()",
                       [out](const QVariant &v) { *out = v.toString(); });
    QTRY_COMPARE_WITH_TIMEOUT(*out, QStringLiteral("Bob"), 15000);
  }

  void downloadsGoToTheirChatsFolder() {
    QTemporaryDir dir;
    QSettings &s = SettingsManager::instance().settings();
    const QVariant before = s.value("defaultDownloadLocation");
    s.setValue("defaultDownloadLocation", dir.path());
    DownloadFolders::setLayout(DownloadFolders::Layout::ByChat);
    DownloadManagerWidget manager;
    QWebEngineProfile profile;
    connect(&profile, &QWebEngineProfile::downloadRequested, &manager,
            &DownloadManagerWidget::downloadRequested);
    QWebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    page.setHtml("<div id=main><header><span dir=auto title=Ana>Ana</span></header></div>"
                 "<a id=a download=f.txt href='data:text/plain,hello'>x</a>",
                 QUrl("https://web.whatsapp.com/"));
    QVERIFY(loaded.wait(15000));
    page.runJavaScript("document.getElementById('a').click()");
    QTRY_COMPARE_WITH_TIMEOUT(contents(dir.filePath("Ana/f.txt")),
                              QByteArray("hello"), 15000);
    DownloadFolders::setLayout(DownloadFolders::Layout::Single);
    before.isValid() ? s.setValue("defaultDownloadLocation", before)
                     : s.remove("defaultDownloadLocation");
  }

  void markAsReadPicksTheRightChat() {
    QWebEngineProfile profile;
    QWebEnginePage page(&profile);
    QSignalSpy loaded(&page, &QWebEnginePage::loadFinished);
    page.setHtml("<script>var seen=[];var chats=["
                 "{formattedTitle:'Ana',id:{_serialized:'1@c.us'},markedUnread:true},"
                 "{formattedTitle:'Twin',id:{_serialized:'2@g.us'}},"
                 "{formattedTitle:'Twin',id:{_serialized:'3@g.us'}}];"
                 "function require(m){return m==='WAWebChatCollection'"
                 "?{ChatCollection:{getModelsArray:function(){return chats}}}"
                 ":{sendSeen:function(o){seen.push(o.chat.id._serialized+"
                 "o.chat.markedUnread+o.afterAvailable)}}}</script>");
    QVERIFY(loaded.wait(15000));
    const auto run = [&](const QString &js) {
      const auto out = std::make_shared<QString>();
      page.runJavaScript(js, [out](const QVariant &v) { *out = v.toString(); });
      [&] { QTRY_VERIFY_WITH_TIMEOUT(!out->isEmpty(), 15000); }();
      return *out;
    };
    QCOMPARE(run(ChatNav::markReadScript("Ana", "tag")), QStringLiteral("ok"));
    QCOMPARE(run(ChatNav::markReadScript("Twin", "3@g.us")), QStringLiteral("ok"));
    // Two chats with that name and no id: better none than the wrong one.
    QCOMPARE(run(ChatNav::markReadScript("Twin", "")), QStringLiteral("not-found"));
    QCOMPARE(run(ChatNav::markReadScript("Nobody", "")), QStringLiteral("not-found"));
    QCOMPARE(run("seen.join()"), QStringLiteral("1@c.usfalsefalse,3@g.usfalsefalse"));
    QCOMPARE(run("require=null;" + ChatNav::markReadScript("Ana", "")),
             QStringLiteral("failed"));
  }

  void popupButtonsDoNotOpenTheChat() {
    NotificationPopup popup(nullptr);
    QSignalSpy pressed(&popup, &NotificationPopup::buttonPressed);
    QSignalSpy clicked(&popup, &NotificationPopup::notification_clicked);
    popup.setButtons({{"read", "Mark as read"}, {"remind", "Remind me"}});
    popup.setButtons({{"read", "Mark as read"}, {"remind", "Remind me"}});
    popup.present(QGuiApplication::primaryScreen(), "Ana", "hi", QPixmap(8, 8));
    auto *read = popup.findChildren<QPushButton *>("read").value(0);
    QCOMPARE(popup.findChildren<QPushButton *>("read").size(), 1);
    QVERIFY(read->isVisibleTo(&popup));
    QTest::mouseClick(read, Qt::LeftButton);
    QCOMPARE(pressed.count(), 1);
    QCOMPARE(pressed.first().first().toString(), QStringLiteral("read"));
    QCOMPARE(clicked.count(), 0);
  }

  // Chromium's own fake camera and microphone (see the flag in CMakeLists.txt).
  void deviceTestReportsWhatItFinds() {
    QSettings &s = SettingsManager::instance().settings();
    const QString camera =
        QStringLiteral("permissions/%1")
            .arg(int(QWebEnginePermission::PermissionType::MediaVideoCapture));
    const QVariant before = s.value(camera);
    s.setValue(camera, false);
    MediaTestDialog dialog;
    QSignalSpy loaded(dialog.page(), &QWebEnginePage::loadFinished);
    dialog.show();
    QVERIFY(loaded.count() || loaded.wait(15000));
    const auto status = [&](const char *what) {
      const QString id = QString::fromLatin1(what);
      dialog.page()->runJavaScript(
          QStringLiteral("document.querySelector('#%1 button').click()").arg(id));
      const auto out = std::make_shared<QString>();
      [&] {
        QTRY_VERIFY_WITH_TIMEOUT(
            (dialog.page()->runJavaScript(
                 QStringLiteral("(function(){var p=document.querySelector('#%1 p');"
                                "return p.className?p.className+'|'+p.textContent:''})()")
                     .arg(id),
                 [out](const QVariant &v) { *out = v.toString(); }),
             !out->isEmpty()),
            15000);
      }();
      return *out;
    };
    const QString cam = status("camera");
    QVERIFY2(cam.startsWith("ok|"), qPrintable(cam));
    // It works here, but WhatsApp was refused it: that has to be said.
    QVERIFY2(cam.contains("WhatsApp"), qPrintable(cam));
    const QString mic = status("mic");
    QVERIFY2(mic.startsWith("ok|"), qPrintable(mic));
    QVERIFY2(!mic.contains("WhatsApp"), qPrintable(mic));
    before.isValid() ? s.setValue(camera, before) : s.remove(camera);
  }

  void aProposalIsHardToAcceptByAccident() {
    MessageProposalDialog d(QStringLiteral("Work"), QStringLiteral("<b>Ana</b>"),
                            QStringLiteral("<i>hi</i>"));
    d.setObjectName(QStringLiteral("proposal"));
    QSignalSpy finished(&d, &QDialog::finished);
    d.show();
    auto *send = d.findChild<QPushButton *>(QStringLiteral("proposalSend"));
    QVERIFY(!send->isEnabled() && !send->isDefault() && !send->autoDefault());
    QCOMPARE(d.findChild<QLabel *>(QStringLiteral("proposalChat"))->textFormat(),
             Qt::PlainText);
    QCOMPARE(d.findChild<QPlainTextEdit *>(QStringLiteral("proposalText"))
                 ->toPlainText(),
             QStringLiteral("<i>hi</i>"));
    QTRY_VERIFY_WITH_TIMEOUT(send->isEnabled() || finished.count(), 4000);
    if (!finished.count())
      QTest::keyClick(&d, Qt::Key_Return);
    QCOMPARE(finished.count(), 1);
    QCOMPARE(d.result(), int(QDialog::Rejected));
    QVERIFY(!d.timedOut());
  }

  void safeModeInstallsNoCustomisation() {
    QWebEngineProfile *profile = WebEngineProfileManager::instance().profile();
    const auto count = [&] { return profile->scripts()->count(); };
    WebEngineProfileManager::instance().applyUserSettings();
    const int normal = count();
    profile->scripts()->clear();
    SafeMode::setOnForTesting(true);
    WebEngineProfileManager::instance().applyUserSettings();
    const int safe = count();
    QVERIFY(!profile->isSpellCheckEnabled());
    SafeMode::setOnForTesting(false);
    WebEngineProfileManager::instance().applyUserSettings();
    QVERIFY2(safe < normal, qPrintable(QString("%1 %2").arg(safe).arg(normal)));
  }

  // Declining the warning must leave everything as it was (the test's modal
  // closer answers every dialog with "no").
  void decliningTheMcpWarningKeepsReadingOff() {
    LocalApi::setReadEnabled(false);
    LocalApi::setEnabled(false);
    QTemporaryDir cache, storage;
    SettingsWidget sw(nullptr, 0, cache.path(), storage.path());
    auto *box = sw.findChild<QCheckBox *>(QStringLiteral("mcpReadCheckBox"));
    QVERIFY(box);
    box->setChecked(true);
    QVERIFY(!box->isChecked());
    QVERIFY(!LocalApi::isReadEnabled());
    QVERIFY(!LocalApi::isEnabled());
  }

  // The whole window, offline: that it can be built, driven and taken down. Not
  // what each thing does, only that nothing is left unwired or crashes.
  void theMainWindowCanBeDriven() {
    const Outside outside(this);
    {
      MainWindow w;
      w.show();
      QTRY_VERIFY(w.isVisible());
      QCOMPARE(w.accountCount(), 1);

      // Every action except the ones that end or replace this process.
      const QList<QAction *> skip{w.m_quitAction, w.m_checkUpdatesAction};
      int tried = 0;
      const auto actions = w.actions();
      for (QAction *a : actions) {
        if (skip.contains(a))
          continue;
        a->trigger();
        QCoreApplication::processEvents();
        ++tried;
      }
      QVERIFY2(tried > 30, qPrintable(QString::number(tried)));
      w.restoreAllWindows();
      if (w.isFullScreen())
        w.showNormal();

      w.showSettings();
      w.showAbout();
      w.showScheduledMessages();
      w.toggleTheme();
      w.togglePrivacyBlur();
      w.toggleChatListStrip();
      w.setDndManual(true);
      w.setDndManual(false);
      w.dndSnoozeFor(1);
      w.setDndManual(false);
      w.handleWebViewTitleChanged("(3) WhatsApp");
      w.handleLoadFinished(false);
      w.handleLoadFinished(true);
      w.loadSchemaUrl("whatsapp://send?phone=34600&text=hi");
      w.showNotification("title", "text");
      w.zoomIn();
      w.zoomReset();
      w.toggleBossHide();
      w.toggleBossHide();
      QTest::qWait(300);

      // Accounts: a second one, side by side, in a window of its own, and gone.
      w.addAccount("second", "Second", true);
      w.refreshAccountTabs();
      QCOMPARE(w.accountCount(), 2);
      w.setActiveAccount(1);
      QVERIFY(w.m_webEngine == w.m_accounts[1].view);
      w.setViewMode(MainWindow::ViewMode::Grid);
      QTest::qWait(100);
      w.setViewMode(MainWindow::ViewMode::Tabs);
      w.detachAccount(1);
      QTRY_VERIFY(w.m_accounts[w.accountIndexForId("second")].window);
      QCOMPARE(w.allWindows().size(), 2);
      w.closeDetachedWindow(w.m_accounts[w.accountIndexForId("second")].window);
      QTRY_COMPARE(w.allWindows().size(), 1);
      w.removeAccount(w.accountIndexForId("second"));
      QCOMPARE(w.accountCount(), 1);
      w.saveWindowLayout();
      QTest::qWait(300);
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  void separateWindowsComeBack() {
    const Outside outside(this);
    QSettings &s = SettingsManager::instance().settings();
    s.setValue("rememberWindowLayout", true);
    const auto isApart = [](MainWindow &w) {
      const int i = w.accountIndexForId("apart");
      return i >= 0 && w.m_accounts[i].window;
    };
    {
      MainWindow w;
      w.show();
      w.addAccount("apart", "Apart", true);
      w.saveAccounts();
      w.detachAccount(w.accountIndexForId("apart"));
      QTRY_VERIFY(isApart(w));
      w.saveWindowLayout();
    }
    {
      MainWindow w;
      w.show();
      QCOMPARE(w.accountCount(), 2);
      QTRY_VERIFY(isApart(w));
      QCOMPARE(w.accountTitle(w.accountIndexForId("apart")), QStringLiteral("Apart"));
      QTest::qWait(300);
    }
    s.setValue("rememberWindowLayout", false);
    {
      MainWindow w;
      w.show();
      QCOMPARE(w.accountCount(), 2);
      QTest::qWait(300);
      QVERIFY(!isApart(w));
      w.removeAccount(w.accountIndexForId("apart"));
      QCOMPARE(w.accountCount(), 1);
    }
  }

  // The page answers its pending questions as it is destroyed.
  void closingWithAQuestionPendingIsSafe() {
    const Outside outside(this);
    for (int i = 0; i < 3; ++i) {
      MainWindow w;
      w.show();
      QTest::qWait(100);
      w.refreshRecentUnread();
      w.countUnreadEverywhere();
      w.translateSelection();
      w.aiSummarizeChat();
    }
  }

  void aLockedAppSendsNothing() {
    const Outside outside(this);
    QSettings &s = SettingsManager::instance().settings();
    s.setValue("asdfg", PassLock::hash("1234"));
    s.setValue("lockscreen", true);
    {
      MainWindow w;
      w.show();
      const int queued = w.m_scheduledMessages->entries().size();
      w.lockApp();
      QVERIFY(w.m_lockWidget && w.m_lockWidget->getIsLocked());
      Messaging::SendCommand cmd;
      cmd.to = "34600000000";
      cmd.message = "hi";
      w.commandSend(cmd);
      QCOMPARE(w.m_scheduledMessages->entries().size(), queued);
      int status = 0;
      w.proposeMessage({}, [&](int code, const QByteArray &) { status = code; });
      QCOMPARE(status, 423);

      auto *code = w.m_lockWidget->findChild<QLineEdit *>("passcodeLogin");
      QVERIFY(code);
      code->setText("9999");
      QTest::keyClick(code, Qt::Key_Return);
      QVERIFY(w.m_lockWidget->getIsLocked());
      code->setText("1234");
      QTest::keyClick(code, Qt::Key_Return);
      QTRY_VERIFY(!w.m_lockWidget->getIsLocked());
      w.commandSend(cmd);
      QCOMPARE(w.m_scheduledMessages->entries().size(), queued + 1);
      for (const auto &e : w.m_scheduledMessages->entries())
        w.m_scheduledMessages->remove(e.id);
      QTest::qWait(300);
    }
    s.remove("asdfg");
    s.remove("lockscreen");
  }

  void theAssistantAndTheTranslatorAnswerInThePage() {
    const Outside outside(this);
    MainWindow w;
    w.show();
    QWebEnginePage *page = w.m_webEngine->page();
    QSignalSpy loaded(page, &QWebEnginePage::loadFinished);
    page->setHtml("<p>x</p>", QUrl("https://web.whatsapp.com/"));
    QVERIFY(loaded.wait(15000));
    const auto says = [&](const QString &text) {
      return ask(page, "document.body.textContent").contains(text);
    };

    Translate::setEnabled(false);
    w.runTranslation("hola", false);
    QTRY_VERIFY(says("Inline translation is off"));
    FakeService translator("{\"translatedText\":\"good morning\"}");
    Translate::setEnabled(true);
    Translate::setEndpoint(translator.url());
    w.runTranslation("  ", false);
    QTRY_VERIFY(says("Select some text"));
    w.runTranslation("buenos días", false);
    QTRY_VERIFY_WITH_TIMEOUT(says("good morning"), 15000);
    QVERIFY(translator.asked.contains("buenos"));

    FakeService model("{\"choices\":[{\"message\":{\"content\":\"short\"}}]}");
    Ai::setEnabled(true);
    Ai::setEndpoint(model.url());
    Ai::setModel("test");
    QString answer;
    w.runAssistant("system", "a long text", [&](const QString &a) { answer = a; });
    QTRY_COMPARE_WITH_TIMEOUT(answer, QStringLiteral("short"), 15000);
    QVERIFY(model.asked.contains("a long text"));
    Ai::setEnabled(false);
    Translate::setEnabled(false);
  }

  void aPageThatKeepsCrashingIsLeftAlone() {
    const Outside outside(this);
    SettingsManager::instance().settings().setValue("autoRestartOnCrash", false);
    MainWindow w;
    w.show();
    m_closed.clear();
    const auto crash = [&] {
      emit w.m_webEngine->renderProcessTerminated(
          QWebEnginePage::CrashedTerminationStatus, 11);
    };
    emit w.m_webEngine->renderProcessTerminated(
        QWebEnginePage::NormalTerminationStatus, 0);
    QCOMPARE(m_closed.size(), 0);
    crash();
    QCOMPARE(m_closed.size(), 1);
    QVERIFY(m_closed.last().contains("reload the page"));
    crash();
    crash();
    QCOMPARE(m_closed.size(), 3);
    QVERIFY(m_closed.last().contains("has stopped reloading"));
  }
};

QTEST_MAIN(TstSettings)
#include "tst_settings.moc"
