// Performance: GPU, processes, memory and cache.
#include "settingswidget.h"

#include "aiassistant.h"
#include "focusmode.h"
#include "hdmedia.h"
#include "linkcleaner.h"
#include "ollama.h"
#include "performance.h"
#include "secretstore.h"
#include "translator.h"
#include "ui_settingswidget.h"
#include "undosend.h"
#include "webengineprofilemanager.h"

#include <QCheckBox>

void SettingsWidget::loadPerformanceSettings() {
  // Populate the cache-type combo once (index maps to the stored token).
  if (ui->cacheTypeComboBox->count() == 0) {
    ui->cacheTypeComboBox->blockSignals(true);
    ui->cacheTypeComboBox->addItem(tr("Disk"), QStringLiteral("disk"));
    ui->cacheTypeComboBox->addItem(tr("Memory"), QStringLiteral("memory"));
    ui->cacheTypeComboBox->addItem(tr("None"), QStringLiteral("none"));
    ui->cacheTypeComboBox->blockSignals(false);
  }

  // Font-hinting combo: item data is the stored token ("" = follow the system).
  if (ui->fontHintingComboBox->count() == 0) {
    ui->fontHintingComboBox->blockSignals(true);
    ui->fontHintingComboBox->addItem(tr("Automatic"), QString());
    ui->fontHintingComboBox->addItem(tr("None"), QStringLiteral("none"));
    ui->fontHintingComboBox->addItem(tr("Slight"), QStringLiteral("slight"));
    ui->fontHintingComboBox->addItem(tr("Medium"), QStringLiteral("medium"));
    ui->fontHintingComboBox->addItem(tr("Full"), QStringLiteral("full"));
    ui->fontHintingComboBox->blockSignals(false);
  }
  {
    const int idx =
        ui->fontHintingComboBox->findData(Performance::fontHinting());
    ui->fontHintingComboBox->blockSignals(true);
    ui->fontHintingComboBox->setCurrentIndex(idx < 0 ? 0 : idx);
    ui->fontHintingComboBox->blockSignals(false);
  }

  const auto set = [](QCheckBox *box, bool v) {
    box->blockSignals(true);
    box->setChecked(v);
    box->blockSignals(false);
  };
  set(ui->disableGpuCheckBox, Performance::disableGpu());
  set(ui->disableGpuCompositingCheckBox, Performance::disableGpuCompositing());
  set(ui->disableGpuVsyncCheckBox, Performance::disableGpuVsync());
  set(ui->inProcessGpuCheckBox, Performance::inProcessGpu());
  set(ui->ignoreGpuBlocklistCheckBox, Performance::ignoreGpuBlocklist());
  set(ui->singleProcessCheckBox, Performance::singleProcess());
  set(ui->processPerSiteCheckBox, Performance::processPerSite());
  set(ui->optimizeForSizeCheckBox, Performance::optimizeForSize());
  set(ui->webrtcShieldCheckBox, Performance::webrtcShield());
  set(ui->cleanLinksCheckBox, LinkCleaner::isEnabled());
  ui->secretStoreLabel->setText(
      SecretStore::keyringAvailable()
          ? tr("Your access keys and the proxy password are kept in the system "
               "keyring.")
          : tr("No system keyring was found, so your access keys and the proxy "
               "password are kept in Whatly's settings file."));
  set(ui->focusModeCheckBox, FocusMode::isEnabled());
  set(ui->hdMediaCheckBox, HdMedia::isEnabled());
  set(ui->undoSendCheckBox, UndoSend::isEnabled());
  ui->undoSendSecondsSpinBox->blockSignals(true);
  ui->undoSendSecondsSpinBox->setValue(UndoSend::seconds());
  ui->undoSendSecondsSpinBox->blockSignals(false);
  set(ui->translateEnabledCheckBox, Translate::isEnabled());
  ui->translateEndpointLineEdit->setText(Translate::endpoint());
  ui->translateApiKeyLineEdit->setText(Translate::apiKey());
  ui->translateTargetLineEdit->setText(Translate::targetLang());
  set(ui->aiEnabledCheckBox, Ai::isEnabled());
  ui->aiEndpointLineEdit->setText(Ai::endpoint());
  ui->aiModelLineEdit->setText(Ai::model());
  ui->aiApiKeyLineEdit->setText(Ai::apiKey());
  if (ui->aiRecommendedCombo->count() == 0) {
    for (const Ollama::RecModel &m : Ollama::recommendedModels())
      ui->aiRecommendedCombo->addItem(
          QStringLiteral("%1  (%2): %3").arg(m.name, m.size, m.note), m.name);
  }
  set(ui->suspendInactiveAccountsCheckBox,
      Performance::suspendInactiveAccounts());
  ui->suspendAfterSpinBox->blockSignals(true);
  ui->suspendAfterSpinBox->setValue(Performance::suspendAfterMinutes());
  ui->suspendAfterSpinBox->blockSignals(false);
  set(ui->unloadOffscreenWindowsCheckBox, Performance::unloadOffscreenWindows());
  // Greyed out rather than hidden while unloading is off: the option has to be
  // readable to be understood, and it does nothing on its own.
  ui->unloadOffscreenWindowsCheckBox->setEnabled(
      Performance::suspendInactiveAccounts());

  ui->jsMemoryLimitSpinBox->blockSignals(true);
  ui->jsMemoryLimitSpinBox->setValue(Performance::jsMemoryLimitMb());
  ui->jsMemoryLimitSpinBox->blockSignals(false);

  ui->cacheMaxSpinBox->blockSignals(true);
  ui->cacheMaxSpinBox->setValue(Performance::cacheMaxMb());
  ui->cacheMaxSpinBox->blockSignals(false);

  ui->cacheTypeComboBox->blockSignals(true);
  const int idx = ui->cacheTypeComboBox->findData(Performance::cacheType());
  ui->cacheTypeComboBox->setCurrentIndex(idx < 0 ? 0 : idx);
  ui->cacheTypeComboBox->blockSignals(false);
}

void SettingsWidget::on_disableGpuCheckBox_toggled(bool checked) {
  Performance::setDisableGpu(checked);
}
void SettingsWidget::on_disableGpuCompositingCheckBox_toggled(bool checked) {
  Performance::setDisableGpuCompositing(checked);
}
void SettingsWidget::on_disableGpuVsyncCheckBox_toggled(bool checked) {
  Performance::setDisableGpuVsync(checked);
}
void SettingsWidget::on_inProcessGpuCheckBox_toggled(bool checked) {
  Performance::setInProcessGpu(checked);
}
void SettingsWidget::on_ignoreGpuBlocklistCheckBox_toggled(bool checked) {
  Performance::setIgnoreGpuBlocklist(checked);
}
void SettingsWidget::on_singleProcessCheckBox_toggled(bool checked) {
  Performance::setSingleProcess(checked);
}
void SettingsWidget::on_processPerSiteCheckBox_toggled(bool checked) {
  Performance::setProcessPerSite(checked);
}
void SettingsWidget::on_optimizeForSizeCheckBox_toggled(bool checked) {
  Performance::setOptimizeForSize(checked);
}
void SettingsWidget::on_jsMemoryLimitSpinBox_valueChanged(int arg1) {
  Performance::setJsMemoryLimitMb(arg1);
}
void SettingsWidget::on_cacheTypeComboBox_currentIndexChanged(int index) {
  Performance::setCacheType(
      ui->cacheTypeComboBox->itemData(index).toString());
}
void SettingsWidget::on_suspendInactiveAccountsCheckBox_toggled(bool checked) {
  Performance::setSuspendInactiveAccounts(checked);
  ui->unloadOffscreenWindowsCheckBox->setEnabled(checked);
}
void SettingsWidget::on_unloadOffscreenWindowsCheckBox_toggled(bool checked) {
  Performance::setUnloadOffscreenWindows(checked);
}
void SettingsWidget::on_suspendAfterSpinBox_valueChanged(int arg1) {
  Performance::setSuspendAfterMinutes(arg1);
}
void SettingsWidget::on_fontHintingComboBox_currentIndexChanged(int index) {
  // Applied as a Chromium flag at start-up, so it takes effect after a restart.
  Performance::setFontHinting(
      ui->fontHintingComboBox->itemData(index).toString());
}
void SettingsWidget::on_cacheMaxSpinBox_valueChanged(int arg1) {
  Performance::setCacheMaxMb(arg1);
}

void SettingsWidget::on_smoothScrollingCheckBox_toggled(bool checked) {
  SettingsManager::instance().settings().setValue("smoothScrolling", checked);
  // Live: applyUserSettings re-applies the QWebEngineSettings attribute to
  // every account profile.
  WebEngineProfileManager::instance().applyUserSettings();
}
