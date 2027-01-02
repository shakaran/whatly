// Themes, fonts, wallpaper, language and zoom.
#include "settingswidget.h"

#include "automatictheme.h"
#include "chattheme.h"
#include "chatwallpaper.h"
#include "common.h"
#include "customcss.h"
#include "dictionaries.h"
#include "performance.h"
#include "ui_settingswidget.h"
#include "webfont.h"

#include <QApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFileDialog>
#include <QImageReader>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTime>
#include <QTimer>

inline bool inRange(unsigned low, unsigned high, unsigned x) {
  return ((x - low) <= (high - low));
}

void SettingsWidget::themeSwitchTimerTimeout() {
  if (SettingsManager::instance()
          .settings()
          .value("automaticTheme", false)
          .toBool()) {
    // start time
    QDateTime sunrise;
    sunrise.setSecsSinceEpoch(
        SettingsManager::instance().settings().value("sunrise").toLongLong());
    // end time
    QDateTime sunset;
    sunset.setSecsSinceEpoch(
        SettingsManager::instance().settings().value("sunset").toLongLong());
    QDateTime currentTime = QDateTime::currentDateTime();

    int sunsetSeconds = QTime(0, 0).secsTo(sunset.time());
    int sunriseSeconds = QTime(0, 0).secsTo(sunrise.time());
    int currentSeconds = QTime(0, 0).secsTo(currentTime.time());

    if (inRange(sunsetSeconds, sunriseSeconds, currentSeconds)) {
      qDebug() << "is night: ";
      ui->themeComboBox->setCurrentIndex(kThemeIndexDark);
    } else {
      qDebug() << "is morn: ";
      ui->themeComboBox->setCurrentIndex(kThemeIndexLight);
    }
  }
}

void SettingsWidget::updateAutomaticTheme() {
  bool automaticThemeSwitching = SettingsManager::instance()
                                     .settings()
                                     .value("automaticTheme", false)
                                     .toBool();
  if (automaticThemeSwitching && !themeSwitchTimer->isActive()) {
    themeSwitchTimer->start();
  } else if (!automaticThemeSwitching) {
    themeSwitchTimer->stop();
  }
}

void SettingsWidget::on_themeComboBox_currentIndexChanged(int index) {
  applyThemeQuirks();
  SettingsManager::instance().settings().setValue(
      "windowTheme", index == kThemeIndexDark ? QStringLiteral("dark")
                                              : QStringLiteral("light"));
  emit updateWindowTheme();
  emit updatePageTheme();
}

void SettingsWidget::applyThemeQuirks() {
  // little quirks
  if (ui->themeComboBox->currentIndex() == kThemeIndexDark) {
    ui->bottomLine->setStyleSheet("background-color: rgb(0, 117, 96);");
    ui->label_7->setStyleSheet(
        "color:#c2c5d1;padding: 0px 8px 0px 8px;background:transparent;");
    ui->headerWidget->setStyleSheet("background-color: qlineargradient("
                                    "spread:reflect, x1:0, y1:1, x2:1, y2:1,"
                                    "stop:0 rgba(0, 117, 96, 255), "
                                    "stop:0.328358 rgba(0, 117, 96, 144),"
                                    "stop:0.61194 rgba(0, 117, 96, 78),"
                                    "stop:0.895522 rgba(0, 117, 96, 6));");
  } else {
    ui->bottomLine->setStyleSheet("background-color: rgb(37, 211, 102);");
    ui->label_7->setStyleSheet(
        "color:#1e1f21;padding: 0px 8px 0px 8px;background:transparent;");
    ui->headerWidget->setStyleSheet("background-color: qlineargradient("
                                    "spread:reflect, x1:0, y1:1, x2:1, y2:1,"
                                    "stop:0 rgba(37, 211, 102, 200), "
                                    "stop:0.328358 rgba(37, 211, 102, 122),"
                                    "stop:0.61194 rgba(37, 211, 102, 68),"
                                    "stop:0.895522 rgba(37, 211, 102, 6));");
  }
}

void SettingsWidget::toggleTheme() {
  // disable automatic theme first
  if (SettingsManager::instance()
          .settings()
          .value("automaticTheme", false)
          .toBool()) {
    emit notify(tr(
        "Automatic theme switching was disabled due to manual theme toggle."));
    ui->automaticThemeCheckBox->setChecked(false);
  }
  if (ui->themeComboBox->currentIndex() == 0) {
    ui->themeComboBox->setCurrentIndex(1);
  } else {
    ui->themeComboBox->setCurrentIndex(0);
  }
}

void SettingsWidget::on_automaticThemeCheckBox_toggled(bool checked) {
  if (checked) {
    AutomaticTheme *automaticTheme = new AutomaticTheme(this);
    automaticTheme->setWindowTitle(QApplication::applicationDisplayName() +
                                   " | Automatic theme switcher setup");
    automaticTheme->setWindowFlag(Qt::Dialog);
    automaticTheme->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(automaticTheme, &AutomaticTheme::destroyed,
            ui->automaticThemeCheckBox, [=]() {
              bool automaticThemeSwitching = SettingsManager::instance()
                                                 .settings()
                                                 .value("automaticTheme", false)
                                                 .toBool();
              ui->automaticThemeCheckBox->setChecked(automaticThemeSwitching);
              if (automaticThemeSwitching)
                themeSwitchTimerTimeout();
              updateAutomaticTheme();
            });
    automaticTheme->show();
  } else {
    SettingsManager::instance().settings().setValue("automaticTheme", false);
    updateAutomaticTheme();
  }
}

void SettingsWidget::on_chooseChatWallpaperButton_clicked() {
  const QString path = QFileDialog::getOpenFileName(
      this, tr("Choose a chat wallpaper"),
      QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
      tr("Images (%1)")
          .arg("*." + QImageReader::supportedImageFormats().join(" *.")));
  if (path.isEmpty())
    return;

  QString error;
  if (!ChatWallpaper::setImage(path, &error)) {
    QMessageBox::warning(this, tr("Chat wallpaper"),
                         tr("Could not use that image: %1").arg(error));
    return;
  }
  updateChatWallpaperButtons();
  emit chatWallpaperChanged();
}

void SettingsWidget::on_clearChatWallpaperButton_clicked() {
  ChatWallpaper::clear();
  updateChatWallpaperButtons();
  emit chatWallpaperChanged();
}

void SettingsWidget::on_chooseCustomCssButton_clicked() {
  const QString path = QFileDialog::getOpenFileName(
      this, tr("Choose a CSS file"),
      QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
      tr("Stylesheets (*.css);;All files (*)"));
  if (path.isEmpty())
    return;

  QString error;
  if (!CustomCss::setFromFile(path, &error)) {
    QMessageBox::warning(this, tr("Custom CSS"),
                         tr("Could not read that file: %1").arg(error));
    return;
  }
  updateCustomCssButtons();
  emit customCssChanged();
}

void SettingsWidget::on_clearCustomCssButton_clicked() {
  CustomCss::clear();
  updateCustomCssButtons();
  emit customCssChanged();
}

void SettingsWidget::updateCustomCssButtons() {
  ui->clearCustomCssButton->setEnabled(CustomCss::isActive());
}

void SettingsWidget::on_followSystemThemeCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("followSystemTheme", checked);
  // When enabled, the manual theme combo and the sunrise/sunset switch no longer
  // decide the theme, so grey them out to say so.
  ui->themeComboBox->setEnabled(!checked);
  ui->automaticThemeCheckBox->setEnabled(!checked);
  emit followSystemThemeChanged();
}

void SettingsWidget::on_interfaceFontSizeSpinBox_valueChanged(int arg1) {
  SettingsManager::instance().settings().setValue("interfaceFontSize", arg1);
  // Apply live so the change is visible without a restart.
  QFont f = qApp->font();
  f.setPointSize(arg1);
  qApp->setFont(f);
}

void SettingsWidget::on_interfaceScaleSpinBox_valueChanged(double arg1) {
  Performance::setInterfaceScaleFactor(arg1);
}

// The themes are data, not UI: adding one to ChatTheme::themes() puts it in
// this list with no change here.
void SettingsWidget::populateChatThemes() {
  ui->chatThemeComboBox->blockSignals(true);
  ui->chatThemeComboBox->clear();
  const QString current = ChatTheme::currentThemeId();
  for (const ChatTheme::Theme &theme : ChatTheme::themes()) {
    ui->chatThemeComboBox->addItem(theme.name, theme.id);
    if (theme.id == current)
      ui->chatThemeComboBox->setCurrentIndex(ui->chatThemeComboBox->count() - 1);
  }
  ui->chatThemeComboBox->blockSignals(false);
}

void SettingsWidget::populateFontFamilies() {
  ui->fontFamilyComboBox->blockSignals(true);
  ui->fontFamilyComboBox->clear();
  const QString current = WebFont::currentFamily();
  // The empty id is WhatsApp's own font; every other entry is a system family
  // whose display text is the family name itself.
  ui->fontFamilyComboBox->addItem(tr("WhatsApp default"), QString());
  for (const QString &family : WebFont::families()) {
    if (family.isEmpty())
      continue;
    ui->fontFamilyComboBox->addItem(family, family);
    if (family == current)
      ui->fontFamilyComboBox->setCurrentIndex(ui->fontFamilyComboBox->count() -
                                              1);
  }
  ui->fontFamilyComboBox->blockSignals(false);
}

void SettingsWidget::on_fontFamilyComboBox_currentIndexChanged(int index) {
  WebFont::setCurrentFamily(ui->fontFamilyComboBox->itemData(index).toString());
  emit fontChanged();
}

void SettingsWidget::on_chatThemeComboBox_currentIndexChanged(int index) {
  ChatTheme::setCurrentThemeId(ui->chatThemeComboBox->itemData(index).toString());
  emit chatThemeChanged();
}

void SettingsWidget::updateChatWallpaperButtons() {
  ui->clearChatWallpaperButton->setEnabled(
      !ChatWallpaper::storedImagePath().isEmpty());
}

// The translations are compiled into the binary as :/i18n/<locale>.qm, so the
// picker is built by listing them: dropping a new .ts into src/i18n and adding
// it to CMakeLists is all it takes for a language to show up here.
// Read from start to end by a native speaker. See docs/TRANSLATIONS.md.
static const QStringList kReviewedLanguages = {QStringLiteral("it_IT")};

void SettingsWidget::updateLanguageNote() {
  QString code = ui->languageComboBox->currentData().toString();
  if (code.isEmpty())
    code = QLocale::system().name();
  // Without a translation it is English, the language it is written in.
  const bool automatic = !code.startsWith(QLatin1String("en")) &&
                         ui->languageComboBox->findData(code) >= 0 &&
                         !kReviewedLanguages.contains(code);
  m_languageNote->setVisible(automatic);
  m_languageNote->setText(
      QStringLiteral("%1 <a href=\"https://github.com/shakaran/whatly/blob/main/docs/"
                     "TRANSLATIONS.md\">%2</a>")
          .arg(tr("No native speaker has reviewed this translation yet.").toHtmlEscaped(),
               tr("Help to improve it").toHtmlEscaped()));
}

void SettingsWidget::populateLanguages() {
  const QString current = SettingsManager::instance()
                              .settings()
                              .value("language")
                              .toString();

  ui->languageComboBox->blockSignals(true);
  ui->languageComboBox->clear();
  // An empty value means "follow the system", which stays the default.
  ui->languageComboBox->addItem(tr("System default"), QString());

  const QFileInfoList files =
      QDir(QStringLiteral(":/i18n")).entryInfoList({QStringLiteral("*.qm")},
                                                   QDir::Files, QDir::Name);
  // English is the language the interface is WRITTEN in, so there is no en.ts to
  // compile and no en.qm to list — which left it as the one language that could
  // not be chosen at all. A system already in English gets it from "System
  // default", but anyone else had no way back to the source strings once they
  // were in a translation, and no way to ask for English in the first place.
  //
  // The entry loads nothing: with "en" stored, installTranslations() finds
  // neither :/i18n/en_US.qm nor :/i18n/en.qm, installs no translator, and the
  // untranslated source is what shows — which IS English.
  //
  // Named in plain, because languageLabel() asks Qt and Qt fills the likeliest
  // territory in for a bare language, giving "American English"; the source
  // strings belong to no territory. The name is not translated, for the same
  // reason the rest of this list is not: a language is named in itself, so that
  // someone who cannot read the current interface language can still find
  // their own.
  bool english = false;
  const QString englishCode = QStringLiteral("en");
  for (const QFileInfo &file : files) {
    const QString code = file.completeBaseName(); // e.g. es_ES
    // In code order with the rest, rather than bolted onto either end.
    if (!english && englishCode < code) {
      ui->languageComboBox->addItem(QStringLiteral("English"), englishCode);
      english = true;
    }
    // Named by the same routine as the spell-check languages, so the two lists
    // that a reader compares — the language Whatly speaks and the languages it
    // checks spelling in — call the same language by the same name. That routine
    // names each language in itself ("português", not "Portuguese"), qualifies it
    // by territory where CLDR's default would otherwise be misleading, and falls
    // back to the bare code for anything Qt does not model.
    ui->languageComboBox->addItem(Dictionaries::languageLabel(code), code);
  }
  // Nothing sorted after it, which would mean a bundle of translations that all
  // sort before "en". Unlikely, and cheap to be right about.
  if (!english)
    ui->languageComboBox->addItem(QStringLiteral("English"), englishCode);

  const int index = ui->languageComboBox->findData(current);
  ui->languageComboBox->setCurrentIndex(index >= 0 ? index : 0);
  ui->languageComboBox->blockSignals(false);
}

void SettingsWidget::on_languageComboBox_currentIndexChanged(int index) {
  const QString code = ui->languageComboBox->itemData(index).toString();
  QSettings &settings = SettingsManager::instance().settings();
  if (settings.value("language").toString() == code)
    return;

  settings.setValue("language", code);
  settings.sync();
  // Qt would need every widget to be rebuilt to retranslate in place, so ask
  // for a restart rather than leave half the interface in the old language.
  emit notify(tr("The interface language will change when you restart %1.")
                  .arg(QApplication::applicationDisplayName()));
}

void SettingsWidget::on_styleComboBox_currentTextChanged(const QString &arg1) {
  applyThemeQuirks();
  SettingsManager::instance().settings().setValue("widgetStyle", arg1);
  emit updateWindowTheme();
  emit updatePageTheme();
}

void SettingsWidget::on_zoomPlus_clicked() {
  double currentFactor = SettingsManager::instance()
                             .settings()
                             .value("zoomFactor", 1.0)
                             .toDouble();
  double newFactor = currentFactor + 0.25;
  ui->zoomFactorSpinBox->setValue(newFactor);
  SettingsManager::instance().settings().setValue(
      "zoomFactor", ui->zoomFactorSpinBox->value());
  emit zoomChanged();
}

void SettingsWidget::on_zoomMinus_clicked() {
  double currentFactor = SettingsManager::instance()
                             .settings()
                             .value("zoomFactor", 1.0)
                             .toDouble();
  double newFactor = currentFactor - 0.25;
  ui->zoomFactorSpinBox->setValue(newFactor);
  SettingsManager::instance().settings().setValue(
      "zoomFactor", ui->zoomFactorSpinBox->value());
  emit zoomChanged();
}

void SettingsWidget::on_zoomReset_clicked() {
  ui->zoomFactorSpinBox->setValue(1.0);
  SettingsManager::instance().settings().setValue(
      "zoomFactor", ui->zoomFactorSpinBox->value());
  emit zoomChanged();
}

void SettingsWidget::on_zoomResetMaximized_clicked() {
  ui->zoomFactorSpinBoxMaximized->setValue(defaultZoomFactorMaximized);
  SettingsManager::instance().settings().setValue(
      "zoomFactorMaximized", ui->zoomFactorSpinBoxMaximized->value());
  emit zoomMaximizedChanged();
}

void SettingsWidget::on_zoomPlusMaximized_clicked() {
  double currentFactor =
      SettingsManager::instance()
          .settings()
          .value("zoomFactorMaximized", defaultZoomFactorMaximized)
          .toDouble();
  double newFactor = currentFactor + 0.25;
  ui->zoomFactorSpinBoxMaximized->setValue(newFactor);
  SettingsManager::instance().settings().setValue(
      "zoomFactorMaximized", ui->zoomFactorSpinBoxMaximized->value());
  emit zoomMaximizedChanged();
}

void SettingsWidget::on_zoomMinusMaximized_clicked() {
  double currentFactor =
      SettingsManager::instance()
          .settings()
          .value("zoomFactorMaximized", defaultZoomFactorMaximized)
          .toDouble();
  double newFactor = currentFactor - 0.25;
  ui->zoomFactorSpinBoxMaximized->setValue(newFactor);
  SettingsManager::instance().settings().setValue(
      "zoomFactorMaximized", ui->zoomFactorSpinBoxMaximized->value());
  emit zoomMaximizedChanged();
}
