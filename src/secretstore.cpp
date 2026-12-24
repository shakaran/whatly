#include "secretstore.h"
#include "portable.h"

#include <QDebug>
#include <QHash>
#include <QSettings>
#include <QUuid>

#if defined(Q_OS_WIN)
#include <windows.h>
#include <wincred.h>
#elif defined(Q_OS_MACOS)
#include <Security/Security.h>
#else
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QEventLoop>
#include <QFileInfo>
#include <QThread>
#include <QTimer>
#include <unistd.h>
#endif

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
// The Secret Service's (oayays).
struct DBusSecret {
  QDBusObjectPath session;
  QByteArray parameters;
  QByteArray value;
  QString contentType;
};
Q_DECLARE_METATYPE(DBusSecret)
static QDBusArgument &operator<<(QDBusArgument &a, const DBusSecret &s) {
  a.beginStructure();
  a << s.session << s.parameters << s.value << s.contentType;
  a.endStructure();
  return a;
}
static const QDBusArgument &operator>>(const QDBusArgument &a, DBusSecret &s) {
  a.beginStructure();
  a >> s.session >> s.parameters >> s.value >> s.contentType;
  a.endStructure();
  return a;
}
using StringMap = QMap<QString, QString>;
Q_DECLARE_METATYPE(StringMap)
#endif

namespace {

#if defined(Q_OS_WIN)

class SystemBackend : public SecretStore::Backend {
  static std::wstring target(const QString &name) {
    return (QStringLiteral("Whatly/") + name).toStdWString();
  }

public:
  bool available() override { return true; }
  bool read(const QString &name, QString *secret, bool) override {
    PCREDENTIALW c = nullptr;
    if (!CredReadW(target(name).c_str(), CRED_TYPE_GENERIC, 0, &c))
      return false;
    *secret = QString::fromUtf8(reinterpret_cast<const char *>(c->CredentialBlob),
                                int(c->CredentialBlobSize));
    CredFree(c);
    return true;
  }
  bool write(const QString &name, const QString &secret, bool) override {
    std::wstring t = target(name);
    QByteArray blob = secret.toUtf8();
    CREDENTIALW c = {};
    c.Type = CRED_TYPE_GENERIC;
    c.TargetName = t.data();
    c.CredentialBlobSize = DWORD(blob.size());
    c.CredentialBlob = reinterpret_cast<LPBYTE>(blob.data());
    c.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&c, 0);
  }
  void remove(const QString &name) override {
    CredDeleteW(target(name).c_str(), CRED_TYPE_GENERIC, 0);
  }
};

#elif defined(Q_OS_MACOS)

class SystemBackend : public SecretStore::Backend {
  static CFMutableDictionaryRef query(const QString &name) {
    CFMutableDictionaryRef d =
        CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                  &kCFTypeDictionaryValueCallBacks);
    CFStringRef account = name.toCFString();
    CFDictionarySetValue(d, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(d, kSecAttrService, CFSTR("Whatly"));
    CFDictionarySetValue(d, kSecAttrAccount, account);
    CFRelease(account);
    return d;
  }

public:
  bool available() override { return true; }
  bool read(const QString &name, QString *secret, bool) override {
    CFMutableDictionaryRef q = query(name);
    CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFTypeRef out = nullptr;
    const OSStatus st = SecItemCopyMatching(q, &out);
    CFRelease(q);
    if (st != errSecSuccess || !out)
      return false;
    *secret = QString::fromUtf8(QByteArray::fromCFData(static_cast<CFDataRef>(out)));
    CFRelease(out);
    return true;
  }
  bool write(const QString &name, const QString &secret, bool) override {
    remove(name);
    CFMutableDictionaryRef q = query(name);
    CFDataRef data = secret.toUtf8().toCFData();
    CFDictionarySetValue(q, kSecValueData, data);
    const OSStatus st = SecItemAdd(q, nullptr);
    CFRelease(data);
    CFRelease(q);
    return st == errSecSuccess;
  }
  void remove(const QString &name) override {
    CFMutableDictionaryRef q = query(name);
    SecItemDelete(q);
    CFRelease(q);
  }
};

#else

const QString kService = QStringLiteral("org.freedesktop.secrets");
const QString kRoot = QStringLiteral("/org/freedesktop/secrets");
const QString kIface = QStringLiteral("org.freedesktop.Secret.");

QDBusMessage call(const QDBusConnection &bus, const QString &path,
                  const QString &iface, const QString &method,
                  const QVariantList &args = {}) {
  QDBusMessage m =
      QDBusMessage::createMethodCall(kService, path, kIface + iface, method);
  m.setArguments(args);
  return bus.call(m, QDBus::Block, 5000);
}

class SystemBackend : public SecretStore::Backend {
  bool m_refused = false; // the user closed the unlock window: do not insist

  static QDBusConnection bus() { return QDBusConnection::sessionBus(); }

  static StringMap attributes(const QString &name) {
    return {{QStringLiteral("application"), QStringLiteral("whatly")},
            {QStringLiteral("name"), name}};
  }

  static QString collection() {
    const QDBusReply<QDBusObjectPath> r =
        call(bus(), kRoot, QStringLiteral("Service"), QStringLiteral("ReadAlias"),
             {QStringLiteral("default")});
    const QString path = r.isValid() ? r.value().path() : QString();
    return path == QLatin1String("/") ? QString() : path;
  }

  static QString openSession() {
    const QDBusMessage r = call(
        bus(), kRoot, QStringLiteral("Service"), QStringLiteral("OpenSession"),
        {QStringLiteral("plain"), QVariant::fromValue(QDBusVariant(QString()))});
    return r.arguments().size() == 2
               ? r.arguments().at(1).value<QDBusObjectPath>().path()
               : QString();
  }
  static void closeSession(const QString &path) {
    call(bus(), path, QStringLiteral("Session"), QStringLiteral("Close"));
  }

  // Asks the system to unlock, and waits. The window it shows belongs to another
  // process, so this runs on a thread of its own with its own event loop: a
  // nested loop on the main thread would run a half-built Whatly.
  bool unlock(const QString &path) {
    if (m_refused)
      return false;
    bool ok = false;
    QThread *t = QThread::create([&ok, path] {
      const QString id = QStringLiteral("whatly-unlock");
      {
        QDBusConnection own =
            QDBusConnection::connectToBus(QDBusConnection::SessionBus, id);
        const QDBusMessage r =
            call(own, kRoot, QStringLiteral("Service"), QStringLiteral("Unlock"),
                 {QVariant::fromValue(QList<QDBusObjectPath>{QDBusObjectPath(path)})});
        const QString prompt = r.arguments().size() == 2
                                   ? r.arguments().at(1).value<QDBusObjectPath>().path()
                                   : QString();
        if (prompt == QLatin1String("/")) {
          ok = true;
        } else if (!prompt.isEmpty()) {
          QDBusInterface i(kService, prompt, kIface + QStringLiteral("Prompt"), own);
          QEventLoop loop;
          // Whatever the answer was, whether it is unlocked is checked after.
          QObject::connect(&i, SIGNAL(Completed(bool, QDBusVariant)), &loop,
                           SLOT(quit()));
          QTimer::singleShot(60000, &loop, &QEventLoop::quit);
          i.asyncCall(QStringLiteral("Prompt"), QString());
          loop.exec();
          ok = true;
        }
      }
      QDBusConnection::disconnectFromBus(id);
    });
    t->start();
    t->wait();
    delete t;
    ok = ok && !isLocked(path);
    m_refused = !ok;
    return ok;
  }

  static bool isLocked(const QString &path) {
    QDBusMessage m = QDBusMessage::createMethodCall(
        kService, path, QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("Get"));
    m.setArguments({kIface + QStringLiteral("Collection"), QStringLiteral("Locked")});
    const QDBusReply<QVariant> r = bus().call(m, QDBus::Block, 5000);
    return !r.isValid() || r.value().toBool();
  }

  // The collection, unlocked, or nothing.
  QString ready(bool mayAsk) {
    const QString path = available() ? collection() : QString();
    if (path.isEmpty() || !isLocked(path))
      return path;
    return mayAsk && unlock(path) ? path : QString();
  }

  static QList<QDBusObjectPath> find(const QString &path, const QString &name) {
    const QDBusReply<QList<QDBusObjectPath>> r =
        call(bus(), path, QStringLiteral("Collection"), QStringLiteral("SearchItems"),
             {QVariant::fromValue(attributes(name))});
    return r.isValid() ? r.value() : QList<QDBusObjectPath>();
  }

public:
  SystemBackend() {
    // AI clients start `whatly --mcp` with almost no environment, and without
    // this the session bus is not found.
    const QString socket = QStringLiteral("/run/user/%1/bus").arg(getuid());
    if (qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS") &&
        QFileInfo::exists(socket))
      qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=" + socket.toUtf8());
    qDBusRegisterMetaType<DBusSecret>();
    qDBusRegisterMetaType<StringMap>();
  }

  bool available() override {
    if (!bus().isConnected())
      return false;
    if (!bus().interface()->isServiceRegistered(kService) &&
        !bus().interface()->activatableServiceNames().value().contains(kService))
      return false;
    return !collection().isEmpty();
  }

  bool read(const QString &name, QString *secret, bool mayAsk) override {
    const QString path = ready(mayAsk);
    const QList<QDBusObjectPath> items =
        path.isEmpty() ? QList<QDBusObjectPath>() : find(path, name);
    if (items.isEmpty())
      return false;
    const QString session = openSession();
    if (session.isEmpty())
      return false;
    const QDBusReply<DBusSecret> r =
        call(bus(), items.first().path(), QStringLiteral("Item"),
             QStringLiteral("GetSecret"),
             {QVariant::fromValue(QDBusObjectPath(session))});
    closeSession(session);
    if (!r.isValid())
      return false;
    *secret = QString::fromUtf8(r.value().value);
    return true;
  }

  bool write(const QString &name, const QString &secret, bool mayAsk) override {
    const QString path = ready(mayAsk);
    const QString session = path.isEmpty() ? QString() : openSession();
    if (session.isEmpty())
      return false;
    const QVariantMap props{
        {kIface + QStringLiteral("Item.Label"), QStringLiteral("Whatly: ") + name},
        {kIface + QStringLiteral("Item.Attributes"),
         QVariant::fromValue(attributes(name))}};
    const DBusSecret s{QDBusObjectPath(session), {}, secret.toUtf8(),
                       QStringLiteral("text/plain; charset=utf8")};
    const QDBusMessage r =
        call(bus(), path, QStringLiteral("Collection"), QStringLiteral("CreateItem"),
             {props, QVariant::fromValue(s), true});
    closeSession(session);
    return r.type() == QDBusMessage::ReplyMessage;
  }

  void remove(const QString &name) override {
    const QString path = ready(false);
    if (path.isEmpty())
      return;
    for (const QDBusObjectPath &item : find(path, name))
      call(bus(), item.path(), QStringLiteral("Item"), QStringLiteral("Delete"));
  }
};

#endif

SecretStore::Backend *g_backend = nullptr;
bool g_backendSet = false;

SecretStore::Backend *backend() {
  if (g_backendSet)
    return g_backend;
  static SystemBackend system;
  // This computer's keyring would stay behind when the folder is moved.
  return Portable::isActive() || qEnvironmentVariableIsSet("WHATLY_NO_KEYRING")
             ? nullptr
             : &system;
}

struct Known {
  QString mark;
  QString secret;
};
QHash<QString, Known> &cache() {
  static QHash<QString, Known> c;
  return c;
}

QString markKey(const QString &key) { return key + QStringLiteral("Keyring"); }

// "whatly/localapi/token", "whatly-work/localapi/token"
QString nameFor(const QSettings &settings, const QString &key) {
  QString file = settings.fileName();
  file = file.mid(qMax(file.lastIndexOf(QLatin1Char('/')),
                       file.lastIndexOf(QLatin1Char('\\'))) + 1);
  for (const char *ext : {".conf", ".plist"})
    if (file.endsWith(QLatin1String(ext)))
      file.chop(int(qstrlen(ext)));
  return file + QLatin1Char('/') + key;
}

// True once the keyring holds the value, read back to be sure.
bool store(QSettings &settings, const QString &key, const QString &secret,
           bool mayAsk) {
  SecretStore::Backend *b = backend();
  const QString name = nameFor(settings, key);
  QString back;
  if (!b || !b->available() || !b->write(name, secret, mayAsk) ||
      !b->read(name, &back, false) || back != secret)
    return false;
  const QString mark = QUuid::createUuid().toString(QUuid::Id128);
  settings.setValue(markKey(key), mark);
  settings.remove(key);
  cache().insert(name, {mark, secret});
  return true;
}

} // namespace

namespace SecretStore {

QString value(QSettings &settings, const QString &key) {
  const QString plain = settings.value(key).toString();
  if (!plain.isEmpty()) {
    store(settings, key, plain, /*mayAsk=*/false);
    return plain;
  }
  const QString mark = settings.value(markKey(key)).toString();
  if (mark.isEmpty())
    return QString();
  const QString name = nameFor(settings, key);
  const Known known = cache().value(name);
  if (known.mark == mark)
    return known.secret;
  QString secret;
  Backend *b = backend();
  if (!b || !b->read(name, &secret, /*mayAsk=*/true)) {
    qWarning().noquote() << "The system keyring did not give" << key;
    return QString();
  }
  cache().insert(name, {mark, secret});
  return secret;
}

void setValue(QSettings &settings, const QString &key, const QString &secret) {
  const bool inKeyring = settings.contains(markKey(key));
  if (secret.isEmpty()) {
    if (inKeyring && backend())
      backend()->remove(nameFor(settings, key));
  } else {
    // The settings window writes on every edit, mostly with nothing new.
    if (inKeyring && value(settings, key) == secret)
      return;
    if (store(settings, key, secret, /*mayAsk=*/true))
      return;
  }
  cache().remove(nameFor(settings, key));
  settings.remove(markKey(key));
  settings.setValue(key, secret);
}

bool keyringAvailable() { return backend() && backend()->available(); }

void copyPlain(QSettings &from, QSettings &to) {
  for (const QString &mark : from.allKeys()) {
    if (!mark.endsWith(QLatin1String("Keyring")))
      continue;
    const QString key = mark.chopped(7);
    const QString secret = value(from, key);
    to.remove(mark);
    if (!secret.isEmpty())
      to.setValue(key, secret);
  }
}

void setBackend(Backend *b) {
  g_backend = b;
  g_backendSet = true;
  cache().clear();
}

} // namespace SecretStore
