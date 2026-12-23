#ifndef SAFEMODE_H
#define SAFEMODE_H

// `--safe-mode`: start with everything that customises the page left out, to
// tell a problem in WhatsApp Web or Qt from one in the user's setup. Nothing is
// written back: the next normal start is as it was.
//
// Left out: GPU and performance switches, custom CSS, JS addons, themes,
// wallpaper, fonts, page tweaks, spell checking and a custom user agent. Kept on
// purpose: the privacy blur, focus mode and undo send, because dropping them
// could show or send something the user counts on them to stop.
namespace SafeMode {

// Read straight from argv: Chromium's flags are fixed before Qt parses anything.
void initFromArgs(int argc, char *argv[]);
bool isOn();
void setOnForTesting(bool on);

} // namespace SafeMode

#endif // SAFEMODE_H
