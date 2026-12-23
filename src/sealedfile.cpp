#include "sealedfile.h"

#include "monocypher/monocypher.h"

#include <QByteArray>
#include <QFile>
#include <QObject>
#include <QRandomGenerator>
#include <QtEndian>

#include <cstdlib>

namespace {

const QByteArray kMagic = QByteArrayLiteral("WHATLYSEALED1\n");
constexpr int kSaltSize = 16;
constexpr int kNonceSize = 24;
constexpr int kMacSize = 16;
constexpr int kHeaderRest = 1 + 4 + kSaltSize + kNonceSize;
constexpr int kChunkHead = 1 + 4 + kMacSize;
constexpr quint32 kChunkSize = 1024 * 1024;

constexpr quint8 kPasses = 3;
constexpr quint32 kBlocks = 64 * 1024; // KiB
// The cost comes from the file when opening, so it has to be bounded: a crafted
// one could otherwise ask for all the memory there is.
constexpr quint8 kMaxPasses = 10;
constexpr quint32 kMinBlocks = 8;
constexpr quint32 kMaxBlocks = 1024 * 1024;

const uint8_t *u8(const QByteArray &b) {
  return reinterpret_cast<const uint8_t *>(b.constData());
}
uint8_t *u8(QByteArray &b) { return reinterpret_cast<uint8_t *>(b.data()); }

void appendU32(QByteArray &b, quint32 v) {
  char raw[4];
  qToLittleEndian(v, raw);
  b.append(raw, 4);
}

QByteArray randomBytes(int n) {
  QByteArray b(n, '\0');
  QRandomGenerator::system()->generate(b.begin(), b.end());
  return b;
}

struct Key {
  uint8_t bytes[32] = {};
  ~Key() { crypto_wipe(bytes, sizeof bytes); }
};

bool deriveKey(const QString &password, const QByteArray &salt, quint8 passes,
               quint32 blocks, Key *key) {
  // Normalised: the same password typed on another system may be composed
  // differently.
  QByteArray pass = password.normalized(QString::NormalizationForm_C).toUtf8();
  void *work = std::malloc(size_t(blocks) * 1024);
  if (!work)
    return false;
  const crypto_argon2_config config{CRYPTO_ARGON2_ID, blocks, passes, 1};
  const crypto_argon2_inputs inputs{u8(std::as_const(pass)), u8(salt),
                                    uint32_t(pass.size()),
                                    uint32_t(salt.size())};
  crypto_argon2(key->bytes, sizeof key->bytes, work, config, inputs,
                crypto_argon2_no_extras);
  std::free(work);
  crypto_wipe(pass.data(), size_t(pass.size()));
  return true;
}

// Up to `size` bytes; fewer only at the end of the input.
QByteArray readUpTo(QIODevice &in, qint64 size) {
  QByteArray out;
  while (out.size() < size) {
    const QByteArray part = in.read(size - out.size());
    if (!part.isEmpty())
      out += part;
    else if (!in.isSequential() ||
             (!in.waitForReadyRead(-1) && in.bytesAvailable() == 0))
      break;
  }
  return out;
}

SealedFile::Result failed(QString *error, const QString &why) {
  if (error)
    *error = why;
  return SealedFile::Result::Failed;
}

} // namespace

namespace SealedFile {

bool isSealed(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) && f.read(kMagic.size()) == kMagic;
}

Result seal(QIODevice &in, QIODevice &out, const QString &password,
            QString *error) {
  const QByteArray salt = randomBytes(kSaltSize);
  const QByteArray nonce = randomBytes(kNonceSize);
  QByteArray header = kMagic;
  header.append(char(kPasses));
  appendU32(header, kBlocks);
  header += salt + nonce;

  Key key;
  if (!deriveKey(password, salt, kPasses, kBlocks, &key))
    return failed(error, QObject::tr("Not enough memory"));
  crypto_aead_ctx ctx;
  crypto_aead_init_x(&ctx, key.bytes, u8(nonce));

  if (out.write(header) != header.size())
    return failed(error, out.errorString());
  QByteArray plain = readUpTo(in, kChunkSize);
  bool first = true;
  while (true) {
    // One chunk ahead, to know which is the last.
    const QByteArray next =
        plain.size() == qsizetype(kChunkSize) ? readUpTo(in, kChunkSize)
                                              : QByteArray();
    const bool last = next.isEmpty();
    QByteArray head;
    head.append(char(last));
    appendU32(head, quint32(plain.size()));
    // The header is bound to the first chunk; the stream state carries it on.
    const QByteArray ad = first ? header + head : head;
    QByteArray cipher(plain.size(), Qt::Uninitialized);
    QByteArray mac(kMacSize, Qt::Uninitialized);
    crypto_aead_write(&ctx, u8(cipher), u8(mac), u8(ad), size_t(ad.size()),
                      u8(std::as_const(plain)), size_t(plain.size()));
    const QByteArray chunk = head + mac + cipher;
    if (out.write(chunk) != chunk.size()) {
      crypto_wipe(&ctx, sizeof ctx);
      return failed(error, out.errorString());
    }
    if (last)
      break;
    plain = next;
    first = false;
  }
  crypto_wipe(&ctx, sizeof ctx);
  return Result::Ok;
}

Result open(QIODevice &in, QIODevice &out, const QString &password,
            QString *error) {
  QByteArray header = readUpTo(in, kMagic.size());
  if (header != kMagic)
    return Result::NotSealed;
  const QByteArray rest = readUpTo(in, kHeaderRest);
  if (rest.size() != kHeaderRest)
    return Result::WrongPassword;
  header += rest;
  const quint8 passes = quint8(rest.at(0));
  const quint32 blocks = qFromLittleEndian<quint32>(rest.constData() + 1);
  if (passes < 1 || passes > kMaxPasses || blocks < kMinBlocks ||
      blocks > kMaxBlocks)
    return Result::WrongPassword;

  Key key;
  if (!deriveKey(password, rest.mid(5, kSaltSize), passes, blocks, &key))
    return failed(error, QObject::tr("Not enough memory"));
  crypto_aead_ctx ctx;
  crypto_aead_init_x(&ctx, key.bytes,
                     u8(rest.mid(5 + kSaltSize, kNonceSize)));

  Result result = Result::WrongPassword;
  for (bool first = true;; first = false) {
    const QByteArray head = readUpTo(in, kChunkHead);
    if (head.size() != kChunkHead)
      break; // cut short
    const quint32 size = qFromLittleEndian<quint32>(head.constData() + 1);
    if (size > kChunkSize)
      break;
    const QByteArray cipher = readUpTo(in, size);
    if (cipher.size() != qsizetype(size))
      break;
    const QByteArray mac = head.mid(5);
    const QByteArray ad = first ? header + head.left(5) : head.left(5);
    QByteArray plain(cipher.size(), Qt::Uninitialized);
    if (crypto_aead_read(&ctx, u8(plain), u8(mac), u8(ad), size_t(ad.size()),
                         u8(cipher), size_t(cipher.size())) != 0)
      break;
    if (out.write(plain) != plain.size()) {
      crypto_wipe(&ctx, sizeof ctx);
      return failed(error, out.errorString());
    }
    if (head.at(0)) {
      // Nothing may follow the last chunk.
      if (readUpTo(in, 1).isEmpty())
        result = Result::Ok;
      break;
    }
  }
  crypto_wipe(&ctx, sizeof ctx);
  return result;
}

} // namespace SealedFile
