#include "downloadmanagerwidget.h"
#include "chatnav.h"
#include "downloadfolders.h"
#include "downloadwidget.h"

#include <QEventLoop>
#include <QPointer>
#include <QTimer>
#include <QWebEnginePage>
#include <memory>

// The chat on screen, which is the one a file is downloaded from. The request has
// to be answered before its signal returns, so this waits, but not for long.
static QString openChatName(QWebEnginePage *page) {
  if (!page)
    return QString();
  const auto name = std::make_shared<QString>();
  QEventLoop loop;
  const QPointer<QEventLoop> waiting(&loop);
  page->runJavaScript(ChatNav::currentChatNameScript(),
                      [name, waiting](const QVariant &v) {
                        *name = v.toString();
                        if (waiting)
                          waiting->quit();
                      });
  QTimer::singleShot(1000, &loop, &QEventLoop::quit);
  loop.exec(QEventLoop::ExcludeUserInputEvents);
  return *name;
}

DownloadManagerWidget::DownloadManagerWidget(QWidget *parent)
    : QWidget(parent), m_numDownloads(0) {
  setupUi(this);
}

void DownloadManagerWidget::acceptDownload(QWebEngineDownloadItem *download) {
  download->accept();
  add(new DownloadWidget(download));
  show();
}

QString DownloadManagerWidget::downloadLocation() const {
  const QString fallback =
      QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) +
      QLatin1Char('/') + QApplication::applicationDisplayName();
  const QString configured =
      SettingsManager::instance()
          .settings()
          .value("defaultDownloadLocation", fallback)
          .toString();
  return configured.isEmpty() ? fallback : configured;
}

void DownloadManagerWidget::downloadRequested(
    QWebEngineDownloadItem *download) {
  Q_ASSERT(download &&
           download->state() == QWebEngineDownloadItem::DownloadRequested);
  QString path = downloadLocation();
  const DownloadFolders::Layout layout = DownloadFolders::layout();
  const QString folder = DownloadFolders::subfolder(
      layout,
      layout == DownloadFolders::Layout::ByChat ? openChatName(download->page())
                                                : QString(),
      download->mimeType());
  if (!folder.isEmpty())
    path += QLatin1Char('/') + folder;

  QDir().mkpath(path);

  auto proposed_file_name =
      path + QLatin1Char('/') + download->downloadFileName();

  QFileInfo p_file_info(proposed_file_name);

  if (p_file_info.exists()) {

    QMessageBox msgBox;
    msgBox.setText(tr("File with same name already exist!"));
    msgBox.setInformativeText(tr("Save file with a new name?"));
    msgBox.setStandardButtons(QMessageBox::Save | QMessageBox::Cancel);
    msgBox.setDefaultButton(QMessageBox::Save);
    switch (msgBox.exec()) {
    case QMessageBox::Save: {
      QString n_proposed_file_name = path + QLatin1Char('/') +
                                     Utils::generateRandomId(5) + "_" +
                                     download->downloadFileName();
      download->setDownloadFileName(n_proposed_file_name);
      acceptDownload(download);
      break;
    }
    case QMessageBox::Cancel:
      break;
    default:
      break;
    }
  } else {
    download->setDownloadFileName(proposed_file_name);
    acceptDownload(download);
  }
}

void DownloadManagerWidget::add(DownloadWidget *downloadWidget) {
  connect(downloadWidget, &DownloadWidget::removeClicked, this,
          &DownloadManagerWidget::remove);
  m_itemsLayout->insertWidget(0, downloadWidget, 0, Qt::AlignTop);
  if (m_numDownloads++ == 0)
    m_zeroItemsLabel->hide();
}

void DownloadManagerWidget::remove(DownloadWidget *downloadWidget) {
  if (downloadWidget != nullptr) {
    m_itemsLayout->removeWidget(downloadWidget);
    downloadWidget->deleteLater();
  }
  if (--m_numDownloads == 0)
    m_zeroItemsLabel->show();
}

void DownloadManagerWidget::on_open_download_dir_clicked() {
  const QString path = downloadLocation();
  QDir().mkpath(path);
  Utils::desktopOpenUrl(path);
}

void DownloadManagerWidget::keyPressEvent(QKeyEvent *e) {
  if (e->key() == Qt::Key_Escape)
    this->close();

  QWidget::keyPressEvent(e);
}

void DownloadManagerWidget::on_clear_all_downlads_clicked() {
  foreach (auto downloadItem, this->findChildren<DownloadWidget *>()) {
    if (downloadItem != nullptr) {
      downloadItem->remove();
    }
  }
}
