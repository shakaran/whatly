#ifndef SECRETSTORE_H
#define SECRETSTORE_H

#include <QString>

class QSettings;

// Keeps tokens and passwords in the system's keyring (Secret Service on Linux,
// Credential Manager on Windows, Keychain on macOS) instead of in the settings
// file. Without a keyring they stay in the file, as they always were.
//
// The settings file only says that the keyring has the value, with a mark that
// changes on every write. So a file with no secrets never touches the keyring,
// and another Whatly process notices that a value changed.
//
// WHATLY_NO_KEYRING=1 turns the keyring off.
namespace SecretStore {

class Backend {
public:
  virtual ~Backend() = default;
  virtual bool available() = 0;
  // `mayAsk`: the system may ask the user to unlock the keyring.
  virtual bool read(const QString &name, QString *secret, bool mayAsk) = 0;
  virtual bool write(const QString &name, const QString &secret, bool mayAsk) = 0;
  virtual void remove(const QString &name) = 0;
};

// Moves a value found in the file to the keyring the first time it is read.
QString value(QSettings &settings, const QString &key);
void setValue(QSettings &settings, const QString &key, const QString &secret);

bool keyringAvailable();

// Writes every secret of `from` into `to` in the clear: for a backup, which has
// to work on another computer.
void copyPlain(QSettings &from, QSettings &to);

// For tests. Not owned; null means no keyring.
void setBackend(Backend *backend);

} // namespace SecretStore

#endif // SECRETSTORE_H
