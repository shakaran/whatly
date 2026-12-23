#ifndef SEALEDFILE_H
#define SEALEDFILE_H

#include <QString>

class QIODevice;

// Password-protected files, for the profile backup: it holds a live WhatsApp
// session, so whoever can read it can use the account.
//
// The key comes from the password through Argon2id, and the content is encrypted
// and authenticated with XChaCha20-Poly1305 in 1 MiB chunks. Each chunk is marked
// as last or not, so a file cut short is refused too. The primitives are
// Monocypher's (src/monocypher); only the framing below is ours:
//
//   "WHATLYSEALED1\n" | passes u8 | blocks u32le (KiB) | salt[16] | nonce[24]
//   then per chunk:   last u8 | size u32le | mac[16] | ciphertext
//
// The header and each chunk's flag and size are authenticated.
namespace SealedFile {

enum class Result {
  Ok,
  NotSealed,     // not one of these files
  WrongPassword, // or damaged: the two cannot be told apart
  Failed,        // a read or write error; *error says which
};

// Reads the header only.
bool isSealed(const QString &path);

// `in` is read until it ends. A sequential device (a process) is waited on.
Result seal(QIODevice &in, QIODevice &out, const QString &password,
            QString *error);
// On anything but Ok, what was written to `out` must be thrown away.
Result open(QIODevice &in, QIODevice &out, const QString &password,
            QString *error);

} // namespace SealedFile

#endif // SEALEDFILE_H
