#include "checkeddownload.h"

#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>

CheckedDownload::CheckedDownload(const PublishedFile &file,
                                 const QString &path, QObject *parent)
    : QObject(parent), m_expected(file),
      m_path(path),
      m_net(new QNetworkAccessManager(this)) {}

CheckedDownload::~CheckedDownload() { cancel(); }

void CheckedDownload::cancel() {
  if (!m_reply)
    return;
  disconnect(m_reply, nullptr, this, nullptr);
  m_reply->abort();
  m_reply->deleteLater();
  m_reply = nullptr;
  m_file.remove();
}

void CheckedDownload::start() {
  // Under another name until it is known to be good.
  m_file.setFileName(m_path + QStringLiteral(".part"));
  if (!QDir().mkpath(QFileInfo(m_path).path()) ||
      !m_file.open(QIODevice::WriteOnly)) {
    emit failed(false);
    return;
  }
  QNetworkRequest request(m_expected.url);
  request.setHeader(QNetworkRequest::UserAgentHeader, QByteArrayLiteral("Whatly"));
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::NoLessSafeRedirectPolicy);
  request.setTransferTimeout(60000); // without any progress
  m_reply = m_net->get(request);
  connect(m_reply, &QNetworkReply::readyRead, this, [this] {
    const QByteArray data = m_reply->readAll();
    m_hash.addData(data);
    if (m_file.write(data) != data.size() || m_file.size() > m_expected.size) {
      m_writeError = m_file.size() <= m_expected.size;
      m_reply->abort();
      return;
    }
    emit progress(int(m_file.size() * 100 / m_expected.size));
  });
  connect(m_reply, &QNetworkReply::finished, this, &CheckedDownload::finish);
}

void CheckedDownload::finish() {
  const bool tooLong = m_file.size() > m_expected.size;
  const bool ok = m_reply->error() == QNetworkReply::NoError;
  m_reply->deleteLater();
  m_reply = nullptr;
  const bool written = m_file.flush() && !m_writeError;
  m_file.close();
  const bool damaged =
      tooLong || (ok && written && m_hash.result().toHex() != m_expected.sha256);
  if (!damaged && ok && written) {
    QFile::remove(m_path);
    if (m_file.rename(m_path)) {
      emit ready(m_path);
      return;
    }
  }
  m_file.remove();
  emit failed(damaged);
}
