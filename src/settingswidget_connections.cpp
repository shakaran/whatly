// The network, the Cloud API, the local API, MCP and webhooks.
#include "settingswidget.h"

#include "autostart.h"
#include "cloudapi.h"
#include "cloudwebhook.h"
#include "localapi.h"
#include "mainwindow.h"
#include "networkproxy.h"
#include "performance.h"
#include "ui_settingswidget.h"
#include "updatechecker.h"

#include <QMessageBox>

void SettingsWidget::loadNetworkSettings() {
  // Autostart: hide the control on platforms where it is not implemented.
  ui->autostartCheckBox->setVisible(Autostart::isSupported());
  if (Autostart::isSupported()) {
    ui->autostartCheckBox->blockSignals(true);
    ui->autostartCheckBox->setChecked(Autostart::isEnabled());
    ui->autostartCheckBox->blockSignals(false);
  }

  ui->alwaysShowAccountTabsCheckBox->blockSignals(true);
  ui->alwaysShowAccountTabsCheckBox->setChecked(
      MainWindow::alwaysShowAccountTabs());
  ui->alwaysShowAccountTabsCheckBox->blockSignals(false);

  updateTitleBarOptionState(); // both window-frame boxes

  ui->checkUpdatesCheckBox->blockSignals(true);
  ui->checkUpdatesCheckBox->setChecked(UpdateChecker::isEnabled());
  ui->checkUpdatesCheckBox->blockSignals(false);

  ui->interfaceScaleSpinBox->blockSignals(true);
  ui->interfaceScaleSpinBox->setValue(Performance::interfaceScaleFactor());
  ui->interfaceScaleSpinBox->blockSignals(false);

  if (ui->proxyModeComboBox->count() == 0) {
    ui->proxyModeComboBox->blockSignals(true);
    ui->proxyModeComboBox->addItem(tr("System"), QStringLiteral("system"));
    ui->proxyModeComboBox->addItem(tr("None (direct)"), QStringLiteral("none"));
    ui->proxyModeComboBox->addItem(tr("SOCKS5"), QStringLiteral("socks5"));
    ui->proxyModeComboBox->addItem(tr("HTTP"), QStringLiteral("http"));
    ui->proxyModeComboBox->blockSignals(false);
  }
  ui->proxyModeComboBox->blockSignals(true);
  const int idx = ui->proxyModeComboBox->findData(NetworkProxy::mode());
  ui->proxyModeComboBox->setCurrentIndex(idx < 0 ? 0 : idx);
  ui->proxyModeComboBox->blockSignals(false);

  ui->proxyHostLineEdit->setText(NetworkProxy::host());
  ui->proxyPortSpinBox->blockSignals(true);
  ui->proxyPortSpinBox->setValue(NetworkProxy::port());
  ui->proxyPortSpinBox->blockSignals(false);
  ui->proxyUserLineEdit->setText(NetworkProxy::user());
  ui->proxyPasswordLineEdit->setText(NetworkProxy::password());

  // The host/port/credentials only make sense for a manual proxy.
  const QString m = NetworkProxy::mode();
  ui->proxyDetailsWidget->setEnabled(m == QLatin1String("socks5") ||
                                     m == QLatin1String("http"));

  // Notification-delivery backend (Linux only; hide the control elsewhere).
#ifdef Q_OS_LINUX
  if (ui->notificationBackendComboBox->count() == 0) {
    ui->notificationBackendComboBox->blockSignals(true);
    ui->notificationBackendComboBox->addItem(tr("Automatic"),
                                             QStringLiteral("auto"));
    ui->notificationBackendComboBox->addItem(tr("Desktop portal (Flatpak)"),
                                             QStringLiteral("portal"));
    ui->notificationBackendComboBox->addItem(tr("System service (libnotify)"),
                                             QStringLiteral("libnotify"));
    ui->notificationBackendComboBox->blockSignals(false);
  }
  {
    const QString backend = SettingsManager::instance()
                                .settings()
                                .value("notificationBackend", "auto")
                                .toString();
    ui->notificationBackendComboBox->blockSignals(true);
    const int bidx = ui->notificationBackendComboBox->findData(backend);
    ui->notificationBackendComboBox->setCurrentIndex(bidx < 0 ? 0 : bidx);
    ui->notificationBackendComboBox->blockSignals(false);
  }
#else
  ui->notificationBackendLabel->setVisible(false);
  ui->notificationBackendComboBox->setVisible(false);
#endif
}

void SettingsWidget::loadCloudApiSettings() {
  ui->cloudPhoneIdEdit->setText(CloudApi::phoneNumberId());
  ui->cloudTokenEdit->setText(CloudApi::accessToken());
  ui->cloudApiVersionEdit->setText(CloudApi::apiVersion());
}

void SettingsWidget::on_cloudPhoneIdEdit_editingFinished() {
  CloudApi::setPhoneNumberId(ui->cloudPhoneIdEdit->text());
}

void SettingsWidget::on_cloudTokenEdit_editingFinished() {
  CloudApi::setAccessToken(ui->cloudTokenEdit->text());
}

void SettingsWidget::on_cloudApiVersionEdit_editingFinished() {
  CloudApi::setApiVersion(ui->cloudApiVersionEdit->text());
}

void SettingsWidget::loadLocalApiSettings() {
  ui->localApiEnabledCheckBox->blockSignals(true);
  ui->localApiEnabledCheckBox->setChecked(LocalApi::isEnabled());
  ui->localApiEnabledCheckBox->blockSignals(false);
  ui->localApiPortSpinBox->blockSignals(true);
  ui->localApiPortSpinBox->setValue(LocalApi::port());
  ui->localApiPortSpinBox->blockSignals(false);
  ui->localApiTokenEdit->setText(LocalApi::token());
  ui->mcpReadCheckBox->blockSignals(true);
  ui->mcpReadCheckBox->setChecked(LocalApi::isReadEnabled());
  ui->mcpReadCheckBox->blockSignals(false);
  ui->mcpProposeCheckBox->blockSignals(true);
  ui->mcpProposeCheckBox->setChecked(LocalApi::isProposeEnabled());
  ui->mcpProposeCheckBox->blockSignals(false);
  ui->localApiEventsCheckBox->blockSignals(true);
  ui->localApiEventsCheckBox->setChecked(LocalApi::isEventsEnabled());
  ui->localApiEventsCheckBox->blockSignals(false);

  ui->webhookEnabledCheckBox->blockSignals(true);
  ui->webhookEnabledCheckBox->setChecked(CloudWebhook::isEnabled());
  ui->webhookEnabledCheckBox->blockSignals(false);
  ui->webhookVerifyTokenEdit->setText(CloudWebhook::verifyToken());
  ui->webhookAppSecretEdit->setText(CloudWebhook::appSecret());
}

void SettingsWidget::on_localApiEnabledCheckBox_toggled(bool checked) {
  LocalApi::setEnabled(checked);
  emit localApiSettingsChanged();
}

void SettingsWidget::on_mcpProposeCheckBox_toggled(bool checked) {
  if (checked) {
    const auto answer = QMessageBox::warning(
        this, tr("Let AI clients propose messages?"),
        tr("AI clients connected to Whatly (MCP) will be able to ask you to send "
           "a message. Whatly shows you the chat and the text, and sends it only "
           "if you accept.\n\n"
           "• The message goes out as yours: read it before you accept.\n"
           "• Text in your chats can manipulate the AI into proposing something "
           "you did not ask for.\n"
           "• Automating WhatsApp Web is not supported by WhatsApp and could get "
           "your account restricted.\n\n"
           "You use this feature at your own risk. Read the limits, the risks "
           "and the disclaimer first:\n"
           "https://github.com/shakaran/whatly/blob/main/docs/MCP.md"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer == QMessageBox::Yes)
      LocalApi::enableProposing();
  } else {
    LocalApi::setProposeEnabled(false);
  }
  loadLocalApiSettings();
  emit localApiSettingsChanged();
}

void SettingsWidget::on_localApiEventsCheckBox_toggled(bool checked) {
  if (checked) {
    const auto answer = QMessageBox::warning(
        this, tr("Tell other programs about new messages?"),
        tr("Any program on this computer that has the bearer token will receive "
           "each message as it arrives, from every chat and account, including "
           "what other people wrote to you.\n\n"
           "Nothing is sent while Whatly is locked, and no chat is opened or "
           "marked as read. Give the token only to programs you trust."),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer == QMessageBox::Yes)
      LocalApi::enableEvents();
  } else {
    LocalApi::setEventsEnabled(false);
  }
  loadLocalApiSettings();
  emit localApiSettingsChanged();
}

void SettingsWidget::on_mcpReadCheckBox_toggled(bool checked) {
  if (checked) {
    // Never on without the risks having been shown.
    const auto answer = QMessageBox::warning(
        this, tr("Let AI clients read your chats?"),
        tr("AI clients connected to Whatly (MCP) will be able to read your chat "
           "list and messages.\n\n"
           "• What they read is sent to the AI service they use, including what "
           "other people wrote to you.\n"
           "• A message can contain text written to manipulate the AI.\n"
           "• Reading a chat opens it, which can send read receipts.\n"
           "• Automating WhatsApp Web is not supported by WhatsApp and could get "
           "your account restricted.\n\n"
           "You use this feature at your own risk. Read the limits, the risks "
           "and the disclaimer first:\n"
           "https://github.com/shakaran/whatly/blob/main/docs/MCP.md"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer == QMessageBox::Yes)
      LocalApi::enableReading();
  } else {
    LocalApi::setReadEnabled(false);
  }
  loadLocalApiSettings(); // enabling also turns the API on and sets a token
  emit localApiSettingsChanged();
}

void SettingsWidget::on_localApiPortSpinBox_valueChanged(int value) {
  LocalApi::setPort(value);
  emit localApiSettingsChanged();
}

void SettingsWidget::on_localApiTokenEdit_editingFinished() {
  LocalApi::setToken(ui->localApiTokenEdit->text());
  emit localApiSettingsChanged();
}

void SettingsWidget::on_webhookEnabledCheckBox_toggled(bool checked) {
  CloudWebhook::setEnabled(checked);
  emit localApiSettingsChanged();
}

void SettingsWidget::on_webhookVerifyTokenEdit_editingFinished() {
  CloudWebhook::setVerifyToken(ui->webhookVerifyTokenEdit->text());
  emit localApiSettingsChanged();
}

void SettingsWidget::on_webhookAppSecretEdit_editingFinished() {
  CloudWebhook::setAppSecret(ui->webhookAppSecretEdit->text());
  emit localApiSettingsChanged();
}

void SettingsWidget::on_proxyModeComboBox_currentIndexChanged(int index) {
  const QString m = ui->proxyModeComboBox->itemData(index).toString();
  NetworkProxy::setMode(m);
  ui->proxyDetailsWidget->setEnabled(m == QLatin1String("socks5") ||
                                     m == QLatin1String("http"));
  NetworkProxy::applyToApplication();
}

void SettingsWidget::on_proxyHostLineEdit_editingFinished() {
  NetworkProxy::setHost(ui->proxyHostLineEdit->text().trimmed());
  NetworkProxy::applyToApplication();
}

void SettingsWidget::on_proxyPortSpinBox_valueChanged(int arg1) {
  NetworkProxy::setPort(arg1);
  NetworkProxy::applyToApplication();
}

void SettingsWidget::on_proxyUserLineEdit_editingFinished() {
  NetworkProxy::setUser(ui->proxyUserLineEdit->text());
  NetworkProxy::applyToApplication();
}

void SettingsWidget::on_proxyPasswordLineEdit_editingFinished() {
  NetworkProxy::setPassword(ui->proxyPasswordLineEdit->text());
  NetworkProxy::applyToApplication();
}
