#ifndef PORTABLE_H
#define PORTABLE_H

#include <QStandardPaths>
#include <QString>

class QSettings;

// Portable mode: everything Whatly keeps goes in a folder next to the program
// instead of the user's own folders and the registry. Making that folder,
// "whatly-portable", is what turns it on. Not on macOS, where a program can be
// run from a copy whose place it does not know.
namespace Portable {

// Before anything reads a setting or a path.
void init();
// The folder, or "" when it is not portable.
QString root();
bool isActive();

// The file that starts Whatly, to run it again now or at the next login. For an
// AppImage that is the .AppImage and not the program inside it, which is on a
// mount that goes away when this process ends.
QString programFile();
// The same, from the running program and what the AppImage runtime said.
QString programFrom(const QString &running, const QString &mount,
                    const QString &image);

// The folder that `program` would use, or "" if there is none it can write in.
QString rootFor(const QString &program);
void setRoot(const QString &root); // for tests

// QStandardPaths::writableLocation(), with Whatly's own places moved.
QString location(QStandardPaths::StandardLocation type);
// The settings named `app`, wherever they are. The caller owns them.
QSettings *openSettings(const QString &organization, const QString &app);

} // namespace Portable

#endif // PORTABLE_H
