#ifndef LINKCLEANER_H
#define LINKCLEANER_H

#include <QUrl>

// Takes the tracking parts (utm_source, fbclid, ...) out of a link before it is
// opened in the browser. Only names that do nothing but identify who clicked:
// anything a site might need is left alone, byte for byte.
namespace LinkCleaner {
bool isEnabled(); // on by default
void setEnabled(bool on);
QUrl clean(const QUrl &url);
} // namespace LinkCleaner

#endif // LINKCLEANER_H
