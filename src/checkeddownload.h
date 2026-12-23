#ifndef CHECKEDDOWNLOAD_H
#define CHECKEDDOWNLOAD_H

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

// A file whose contents are known before it is downloaded.
struct PublishedFile {
  QUrl url;
  QByteArray sha256; // 64 lower-case hex digits
  qint64 size = 0;
  bool isValid() const { return url.isValid(); }
};

// Downloads one to `path`, where it appears only if it is exactly that file.
class CheckedDownload : public QObject {
  Q_OBJECT
public:
  CheckedDownload(const PublishedFile &file, const QString &path,
                  QObject *parent = nullptr);
  ~CheckedDownload() override;
  void start();
  void cancel();

signals:
  void progress(int percent);
  void ready(const QString &path);
  // `damaged` when it arrived but is not the file that was published.
  void failed(bool damaged);

private:
  void finish();
  PublishedFile m_expected;
  QString m_path;
  QFile m_file;
  QCryptographicHash m_hash{QCryptographicHash::Sha256};
  QNetworkAccessManager *m_net;
  QNetworkReply *m_reply = nullptr;
  bool m_writeError = false;
};

#endif // CHECKEDDOWNLOAD_H
