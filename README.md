<div align="center">

<img src="docs/img/logo.png" width="120" alt="Whatly logo"/>

# Whatly

**A feature-rich desktop client for WhatsApp Web.**
Native window, system tray, notifications, chat themes, privacy blur,
multiple accounts, spell-check and more — on **Linux** and **Windows**, with an
experimental **macOS** build.

[![Release](https://img.shields.io/github/v/release/shakaran/whatly?sort=semver&color=0d9488&label=release)](https://github.com/shakaran/whatly/releases/latest)
[![Windows Build](https://github.com/shakaran/whatly/actions/workflows/windows-build.yml/badge.svg)](https://github.com/shakaran/whatly/actions/workflows/windows-build.yml)
[![OpenSSF Scorecard](https://api.scorecard.dev/projects/github.com/shakaran/whatly/badge)](https://scorecard.dev/viewer/?uri=github.com/shakaran/whatly)
[![codecov](https://codecov.io/gh/shakaran/whatly/branch/main/graph/badge.svg)](https://codecov.io/gh/shakaran/whatly)
[![Downloads](https://img.shields.io/github/downloads/shakaran/whatly/total?color=0d9488&label=downloads)](https://github.com/shakaran/whatly/releases)
[![Downloads (latest)](https://img.shields.io/github/downloads/shakaran/whatly/latest/total?color=0d9488&label=downloads%40latest)](https://github.com/shakaran/whatly/releases/latest)
[![License: MIT](https://img.shields.io/github/license/shakaran/whatly?color=0d9488)](LICENSE)
[![Stars](https://img.shields.io/github/stars/shakaran/whatly?color=0d9488)](https://github.com/shakaran/whatly/stargazers)
![Linux](https://img.shields.io/badge/Linux-supported-FCC624?logo=linux&logoColor=black&labelColor=555555)
![Windows](https://img.shields.io/badge/Windows-supported-0078D6?logo=windows&logoColor=white&labelColor=555555)
![macOS](https://img.shields.io/badge/macOS-experimental-C084FC?logo=apple&logoColor=white&labelColor=555555)
![Qt](https://img.shields.io/badge/Qt-6.10%2B-41cd52?logo=qt&logoColor=white)
![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)
[![whatly](https://snapcraft.io/whatly/badge.svg)](https://snapcraft.io/whatly)
[![whatly](https://snapcraft.io/whatly/trending.svg?name=0)](https://snapcraft.io/whatly)
[![Sponsor](https://img.shields.io/badge/Sponsor-GitHub-EA4AAA?logo=githubsponsors&logoColor=white)](https://github.com/sponsors/shakaran)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-support-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/shakaran)
[![Wise](https://img.shields.io/badge/Wise-donate-9FE870?logo=wise&logoColor=163300)](https://wise.com/pay/me/angelg1148)

<a href="https://snapcraft.io/whatly">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://snapcraft.io/en/dark/install.svg">
    <img alt="Get it from the Snap Store" src="https://snapcraft.io/en/light/install.svg" height="52">
  </picture>
</a>

<br/>

<img src="docs/img/banner.png" width="820" alt="Whatly"/>

</div>

---

> **This is a fork.** It is maintained by [Ángel Guzmán Maeso](https://shakaran.net)
> ([@shakaran](https://github.com/shakaran)) and builds on the original
> [WhatSie](https://github.com/keshavbhatt/whatsie) created by
> **Keshav Bhatt**, which remains MIT-licensed. All upstream copyright and
> authorship is preserved — see [LICENSE](LICENSE). *Whatly is not affiliated
> with, endorsed by, or connected to WhatsApp or Meta.*

## ✨ Highlights

|  |  |
|---|---|
| 👥 **Multiple accounts** | Separate windows *or* tabs in one window, each a fully separate session. The tray badge sums the unread count across them all. |
| 🎨 **Chat themes** | 14 themes that recolour WhatsApp Web itself, plus your own **wallpaper** behind the messages and load-your-own **custom CSS**. |
| 🕶️ **Privacy blur** | Blur the chat list and open conversation until you hover, so nobody reads over your shoulder. Five levels. |
| 🔤 **Spell checker** | Actually works — Chromium `.bdic` dictionaries are shipped, and you can check against **several languages at once**. |
| 🖥️ **Native integration** | System tray with a **monochrome** option and live connection status, desktop notifications, an app lock, a download manager, global shortcuts. |
| 🌗 **Follows your desktop** | Optionally track the system light/dark preference, live. |
| 🌍 **91 languages** | The interface is translated, with an in-app language picker. |
| 🤖 **AI & translation** | Optional inline translation (LibreTranslate) and an AI assistant (OpenAI-compatible or a local Ollama) that summarises chats, redrafts your message or suggests a reply — the text never touches WhatsApp Web. |
| 🪟 **Windows 10+** | One codebase, native toasts and a proper GUI executable. |
| 🍎 **macOS** *(experimental)* | Builds as an unsigned `.app`/`.dmg`; not yet runtime-validated. |

## What Whatly is (and is not)

Whatly is a **desktop wrapper around [web.whatsapp.com](https://web.whatsapp.com)**.
It gives WhatsApp Web a native window with system integration — tray, notifications,
themes, an app lock, shortcuts, a download manager — but the chat interface itself
is WhatsApp's own web client, running in Qt WebEngine.

That distinction decides where a problem belongs:

- **WhatsApp Web's limits are not Whatly bugs.** WhatsApp Web lags behind the
  phone app for some message types, so you may see *"your version of WhatsApp Web
  doesn't support it"*. The same message appears in Chrome or Firefox — only Meta
  can change that.
- **WhatsApp Web's shortcuts come from WhatsApp**, not from Whatly, so they never
  appear in the app's shortcut list (see [Keyboard shortcuts](#keyboard-shortcuts)).
- **Whatly is not a WhatsApp client of its own**: it does not implement the
  protocol, store your messages or talk to WhatsApp's servers directly.

## What's new in this fork

On top of upstream WhatSie, this fork adds:

- **Scheduled messages** — write a message to any number and have Whatly send it
  later. The schedule is saved to disk, so a message still goes out even if the
  app was closed when it came due: the next time you open Whatly, anything overdue
  is sent as a catch-up, and while the app is open a timer sends due messages on
  time. If the chat does not open, it tries again twice and then tells you.
  Manage the queue from **Scheduled messages…** in the tray menu.
- **Pick the font family** — render WhatsApp Web's text in any font installed on
  your system (Settings → Appearance). Emoji, icons and monospaced message
  formatting are left untouched.
- **Hide muted status updates** — an optional toggle removes the "Muted updates"
  section of the Status panel, so statuses from muted contacts do not show up.
- **Multiple WhatsApp accounts** — as separate windows with
  `whatly --profile=<name>`, as tabs inside one window, or **all at once in a
  grid** (tray menu → *Grid view*, or <kbd>Ctrl</kbd>+<kbd>G</kbd>). Each account
  is a fully separate session with its own storage; the tray badge sums the
  unread count across all of them. Add a tab with the **+**, and rename,
  assign a custom accent color or notification sound, or remove one by
  right-clicking it (multi-account notifications also prefix `[Account]`). With
  a single account the tab bar is hidden, so nothing changes if you do not use
  this.
- **Spell checker** — actually works now. Qt WebEngine needs Chromium `.bdic`
  dictionaries, not hunspell's; the fork converts and ships them, so the language
  list is no longer empty. Pick **one or several** languages in Settings and
  Chromium checks against all of them at once.
- **Chat themes, wallpaper and a privacy blur** — recolour WhatsApp Web (14
  themes), set your own image behind the chats, or blur them until you hover so
  nobody reads over your shoulder. Toggle the theme and the blur from buttons in
  WhatsApp's own sidebar.
- **Custom CSS, JavaScript addons and smooth scrolling** — load a community
  stylesheet (catppuccin and friends) to restyle WhatsApp Web, add your own
  `.js` addons (each runs in its own sandbox, toggle them individually), and turn
  on animated scrolling. Custom CSS and addons are stored **per account**.
- **Command palette** — <kbd>Ctrl</kbd>+<kbd>K</kbd> fuzzy-jumps to any action,
  setting, account, saved reply, listed conversation (`Chat: <name>`), or
  built-in **image annotator** (`Annotate & paste image…` to blur, crop, or
  mark up a screenshot before sending).
- **MPRIS2 media controls** *(Linux)* — exposes `org.mpris.MediaPlayer2.whatly`
  on D-Bus so desktop media keys (Play/Pause/Stop) control voice notes and
  videos, and pauses playback when activating the Boss Key.
- **Notification rules** — a daily **Do Not Disturb** window that holds popups
  back (badges still update), **VIP contacts** and **highlight keywords** that
  always break through, **muted contacts** that stay silent, and
  **screen-lock DND / auto-reply** toggles. Clicking a notification also focuses
  the message box, so you can reply by just typing.
- **Recurring schedules and reminders** — a scheduled message can repeat daily,
  on weekdays or weekly, and a *remind me* mode notifies you instead of sending.
- **Saved replies** — keep the texts you send often and insert one from the
  command palette, with dynamic placeholders (`{date}`, `{time}`, `{datetime}`,
  `{clipboard}`, and `{contact}`).
- **Deep links & protocol handlers** — open `whatsapp://`, `whatly://`,
  `https://api.whatsapp.com/send`, `https://wa.me/`, and group invite links
  directly in Whatly (registered in the Linux `.desktop` file and Windows
  `.msi` installer).
- **Focus mode** — mask contact names and message previews in the chat list
  (hover to reveal one) while the open conversation stays readable: for screen
  sharing and shoulder-surfing.
- **Screen sharing that works** — a screen/window picker plus PipeWire capture
  via the desktop portal, so calls can share a screen on Wayland and X11.
- **Profile backup & restore** — export an entire account (settings, session and
  addons) to a file encrypted with your password, and import it back. Archives
  made by older versions (`.tar.gz`) still import.
- **Customisable keyboard shortcuts**, an **update checker**, a **storage
  manager** with its own *Clear cache*, and **lock-on-screen-lock**.
- **Performance & privacy controls** — the rendering-engine switches that used to
  be hard-coded are now yours: turn GPU acceleration back on (or off), ignore the
  driver blocklist, pick a lower-memory process model, cap the JavaScript heap,
  choose the HTTP cache type/size, and shield your local IP from WebRTC leaks
  (Settings → *Performance & Privacy*). The JavaScript engine now defaults to
  **optimize-for-size**, trimming the idle memory footprint of an always-on tray
  app, and you can toggle it off if you prefer speed.
- **Network proxy** — route Whatly through your system proxy, none (direct), or a
  manual SOCKS5 / HTTP proxy with optional credentials (Settings → *Network &
  Startup*).
- **Start at login, interface scale and an optional custom window frame** — have
  Whatly launch when you log in, set a UI scale factor without an environment
  variable, or replace the system title bar with Whatly's own slim one
  (frameless, off by default).
- **Portal notifications** — on Linux, notifications can go through the XDG
  desktop portal (Flatpak-friendly) or the system service; *Automatic* picks the
  right one.
- **A first-run wizard** — a short welcome that sets a few sensible defaults, then
  points at the QR code to sign in.
- **A smarter system tray** — an optional **monochrome** icon that matches your
  panel, an unread-count badge, and a **connection-status** dim when WhatsApp is
  offline.
- **Follow the system light/dark theme**, live, if you want the window chrome to
  track your desktop.
- **A bug report you can actually file** — <kbd>F1</kbd> opens About; its *Report
  a Bug* button opens a GitHub issue with the version, commit, memory use of the
  whole process tree, and the recent log (including WhatsApp Web's console)
  already filled in.
- **Windows 10+ support** from a single codebase — platform-specific pieces are
  behind `Q_OS_*` guards, so Linux behaviour is unchanged. Native toast
  notifications, Win32 Caps Lock detection and a GUI-subsystem executable with
  icon/version resources. Every push is compile-checked by a Windows CI workflow.
- **Experimental macOS build** — a CI job builds a `.app` bundle and packages a
  `.dmg`, attached to each release. It is unsigned (first launch needs a
  right-click → *Open*) and not yet validated at runtime; feedback welcome.
- **Connection watchdog** — WhatsApp Web's WebSocket can die or freeze, leaving
  the app stuck on *"Connecting…"* with messages that never send. A health probe
  now detects it, shows a dismissible banner with a *Retry now* button,
  preserves any unsent draft text, and reloads the page automatically (capped at
  3 quick attempts per hang before slowing to every 10 minutes).
- **Self-updating User-Agent** — the reported Chrome version is derived from the
  bundled Chromium instead of being hardcoded, so it can no longer go stale and
  get the client treated as an outdated browser. It follows Qt WebEngine upgrades
  automatically.
- **"Identify as Whatly in linked devices"** — linked sessions show up on your
  phone as *"Whatly for Linux"* (or the matching platform) with a desktop icon,
  instead of a generic *"Google Chrome (Linux)"*. Applies to devices linked
  afterwards.
- **"Close emoji/sticker panel when clicking outside"** (opt-in) — WhatsApp Web
  otherwise keeps the expressions panel open until its button is pressed again.
- **It no longer stalls a KDE logout, and Quit actually quits** — the
  minimize-to-tray veto used to cancel the session-end close, so logging out
  waited on the app; a session-end close is now honoured as a real quit.
- **Safer cache clearing & auto-cleanup** — the "clear cache" action refuses
  any path that is not inside the app's own storage, so it can never run a
  recursive delete on your home directory. An optional 30-day cache
  auto-cleanup toggle in Command Palette prunes stale cache files on startup
  without touching session stores (`IndexedDB`, `Cookies`, `Local Storage`).
- **Recovers from a start-up crash** — if the browser engine aborts while
  bringing up GPU/GL against an incompatible driver (before WhatsApp Web even
  loads), the next launch automatically falls back to safer software rendering
  and tells you; a clean start resets it. Chromium's own output is also logged
  to a file so the cause lands in a bug report instead of the system journal.
- **Voice notes to text** on your own computer. A *Transcribe* button under each
  voice note writes what it says, in the language it is in. Nothing is sent
  anywhere, and the other person is not told that you heard it. Off by default;
  turn it on in *Settings → AI & translation*, which downloads a speech model
  once. It uses [whisper.cpp](https://github.com/ggml-org/whisper.cpp).
- **Search in all your exported chats** by words, chat and date, with the messages
  around each result. Nothing is indexed or copied: it reads the folder you
  exported to.
- **Portable mode** (Windows and Linux): with a folder called `whatly-portable` next
  to the program, everything is kept in it. See [Portable mode](#portable-mode).
- **Accessible**: every control has a name for screen readers, and the keyboard
  goes through *Settings* in the order you see.
- **Settings, reorganised** — the long settings list is grouped into themed,
  collapsible sections (Basics, Appearance, Notifications, Chatting, Privacy &
  Lock, Window & zoom, Advanced), with only the first open on launch.
- **Send from the command line and a local API** — `whatly --send` delivers a
  message (text, media, or a reusable template) through the running session, to
  a phone number or to a contact/group by name; an opt-in loopback HTTP API does
  the same over HTTP for scripts and automations.
  With a separate permission it also reports each new message to your scripts.
  See [`docs/LOCAL_API.md`](docs/LOCAL_API.md).
- **Cloud API backend** — send through the Meta WhatsApp Business Cloud API with
  no browser session, and receive incoming messages via webhooks so the
  **auto-reply** rules (exact / contains / hashtag / regex) can answer over the
  cloud too.
- **Multi-window account tabs** — Chrome-style tabs for multiple accounts,
  detachable per-account windows, and a resizable grid view.
- **Zoom buttons in WhatsApp's sidebar** — scale the page live without opening
  Settings.
- **AI assistant** — summarise a chat or your unread chats, or redraft your
  message (shorter, friendlier, more formal) and suggest a reply, through an
  OpenAI-compatible endpoint or a **local Ollama** (a light-model downloader is
  built in). The request is made by the app, so the endpoint and key never reach
  WhatsApp Web; with a local runner the text never leaves your machine. Actions
  live in the command palette and Shortcuts.
- **MCP server for AI clients** (off by default): `whatly --mcp` lets a client
  such as Claude Code list your chats and read messages and, if you allow it,
  propose a message that is sent only when you accept it. What it reads
  goes to that client's AI provider. Read the limits, the risks and the
  disclaimer in [`docs/MCP.md`](docs/MCP.md) first.
- **Notification buttons**: *Mark as read* and *Remind me in 1 hour*, without
  opening the chat. On Windows and macOS they need Whatly's popup style, because
  the system's notifications cannot show buttons.
- **Device test**: check the camera, microphone, speakers and screen sharing
  before a call (*Settings → Advanced*).
- **Links without trackers**: `utm_source`, `fbclid` and similar are removed when
  a link opens in your browser (*Settings → Privacy & Lock* turns it off).
- **Inline translation** — translate the message box or a selection through a
  **LibreTranslate**-compatible service, into the app's language or a target you
  set. Same privacy shape: the request comes from the app, not WhatsApp Web.
- **Undo send** — optionally hold a message for a few seconds after
  <kbd>Enter</kbd>, showing an *Undo* button before it actually goes out; press
  <kbd>Enter</kbd> again to send at once.
- **Boss key** — <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>H</kbd> hides every Whatly
  window at once and suppresses message popups while hidden; press it again (or
  use the tray) to bring them back. Unread badges keep updating meanwhile.
- **Export a chat** — save a whole conversation, media included, to a folder.
- **Export several chats**: each to its own folder, without opening them or marking
  them as read. Exporting again adds only what is new. Messages that WhatsApp keeps
  only on your phone are left out.
- **Unread in all accounts**: the pending chats of every account in one window,
  to open them, mark them as read or be reminded tomorrow.
- **Waiting for a reply**: the chats where you wrote last and nobody has answered
  for some days. Open them, or get a reminder the next morning.
- **Downloads in folders**: one per chat, or by type of file (*Settings*).
- **Videos in the system's player**: when this build cannot play a video, *Open with
  the system player* downloads it and opens it there. The copy is deleted when
  Whatly closes.
- **Keys in the system keyring**: access keys and the proxy password are kept in the
  system keyring (Secret Service, Windows Credential Manager or macOS Keychain). If
  there is none, they stay in the settings file. `WHATLY_NO_KEYRING=1` turns it off.
- **In-app update on Windows**: with the `.msi`, clicking the update notice
  downloads the new installer, checks its published SHA-256, installs it and opens
  Whatly again.
- **In-app self-update for the AppImage** — the portable build can update itself
  in place with AppImageUpdate, fetching only the parts that changed and
  **verifying the new image's GPG signature** against the key compiled into the
  build before restarting into it; a tampered image is rejected and rolled back.
  A manual **Check for updates** (tray menu and command palette) forces a check
  and reports the result either way.
- **Free memory by unloading idle accounts** — accounts you are not viewing can
  be unloaded after a delay and reload where they were when you return, so an
  always-on multi-account setup keeps a smaller footprint.
- **First-run spell-check dictionary** — on a fresh install Whatly fetches the
  dictionary matching your system language automatically, so the spell checker is
  useful out of the box without shipping one dictionary for everybody.
- **Configurable linking browser name** — *Identify as Whatly in linked devices*
  now takes a browser name: leave it empty for a clean *"Whatly"* label, or set a
  browser WhatsApp recognises (such as Chrome) when linking by phone number needs
  it.

## Screenshots

<div align="center">

<a href="https://youtu.be/SObO0PqbTzQ" title="Watch the 30-second promo"><img src="https://img.youtube.com/vi/SObO0PqbTzQ/maxresdefault.jpg" width="720" alt="▶ Watch the Whatly promo (30s)"/></a>
<br/><sub>▶ <a href="https://youtu.be/SObO0PqbTzQ">Watch the 30-second promo</a></sub>

<img src="docs/img/card-main-dark.png" width="720" alt="Whatly — main screen, dark theme"/>
<br/>
<img src="docs/img/card-main-light.png" width="720" alt="Whatly — main screen, light theme"/>
<br/>
<img src="docs/img/card-scheduled.png" width="720" alt="Whatly — schedule messages"/>

</div>

<sub>The chat list is shown with the <b>privacy blur</b> on — that is the feature in action, not a redaction. More screenshots appear next to the features they show, below.</sub>

## Key features

- Light and Dark themes with automatic, time-based switching — or **follow the system**
- Native desktop notifications *and* a configurable custom popup
- Global keyboard shortcuts
- Built-in download manager
- Mute audio, disable notifications, do-not-disturb
- App lock, with auto-lock after an interval
- Hardware-permission manager (camera, microphone, …)
- Spell checker with 31 dictionaries, **several active at once**
- Fine-grained control over the web view:
	+ Full-view mode, configurable page zoom per window state
	+ Native vs. custom notifications, configurable popup timeout
	+ Disable auto-playback of media
	+ Minimize to tray on start, single-click hide to tray
	+ Switchable download location
	+ Configurable close-button action and User-Agent
	+ Storage management (clear residual cache and persistent data — safely)
	+ Close emoji/sticker panel when clicking outside (opt-in)
	+ Identify as Whatly in linked devices, with a desktop icon

<div align="center">

<img src="docs/img/card-chat.png" width="380" alt="Chat themes and a privacy blur"/>
<img src="docs/img/card-themes.png" width="380" alt="Fourteen chat themes"/>
<img src="docs/img/card-wallpaper.png" width="380" alt="Chat wallpaper"/>
<img src="docs/img/card-lightdark.png" width="380" alt="Light and dark window theme"/>
<img src="docs/img/card-sidebar.png" width="380" alt="Theme and blur buttons in the sidebar"/>
<img src="docs/img/card-lock.png" width="380" alt="App lock"/>
<img src="docs/img/card-tray.png" width="380" alt="A smarter system tray"/>
<img src="docs/img/card-notifications.png" width="380" alt="Native notifications"/>
<img src="docs/img/card-watchdog.png" width="380" alt="Connection watchdog"/>
<img src="docs/img/card-settings.png" width="380" alt="Every feature is a toggle"/>
<img src="docs/img/card-about.png" width="380" alt="One-click bug reports"/>

</div>

## Install

<img src="docs/img/banner-install.png" width="100%" alt="Install"/>

<div align="center">
<img src="docs/img/card-installers.png" width="720" alt="Available as snap, Flatpak, AppImage, deb, RPM, AUR and Windows"/>
</div>

### Linux

**Snap** — on any distribution with `snapd`:

```bash
snap install whatly
```

<a href="https://snapcraft.io/whatly">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://snapcraft.io/en/dark/install.svg">
    <img alt="Get it from the Snap Store" src="https://snapcraft.io/en/light/install.svg" height="52">
  </picture>
</a>

A few interfaces do not connect automatically. **For voice and video calls**,
connect the camera, microphone, and device-observation interfaces (and, to keep
the screen awake during a call, the screen-inhibit interface):

```bash
sudo snap connect whatly:camera
sudo snap connect whatly:audio-record
sudo snap connect whatly:screen-inhibit-control
sudo snap connect whatly:hardware-observe
sudo snap connect whatly:mount-observe
sudo snap connect whatly:network-observe
sudo snap connect whatly:password-manager-service   # keys in the system keyring
# optional: access removable drives when attaching files
sudo snap connect whatly:removable-media
```

Then open **Settings | Feature Permissions** inside Whatly, enable
`MediaAudioCapture`, `MediaVideoCapture`, and `MediaAudioVideoCapture`, and
completely quit Whatly (including from the system tray) before reopening it.

**Flatpak** — a `whatly.flatpak` bundle is attached to each
[release](https://github.com/shakaran/whatly/releases):

```bash
flatpak install --user whatly.flatpak
flatpak run net.shakaran.whatly
```

To build it yourself: `packaging/flatpak/build-flatpak.sh`.

**AppImage** — download `Whatly-<version>-x86_64.AppImage` from the
[release](https://github.com/shakaran/whatly/releases), make it executable and
run it. The matching `.zsync` gives it delta auto-updates via AppImageUpdate:

```bash
chmod +x Whatly-*-x86_64.AppImage
./Whatly-*-x86_64.AppImage
```

If you move the file, turn *start with the system* off and on again. In 7.9.2 and
older, *Restart now* leaves a `whatly` process at 100% CPU and opens nothing: end it
and open the AppImage again.

**Debian/Ubuntu and Fedora** — `debian/` and `packaging/rpm/whatly.spec` build a
native `.deb` and RPM; see [packaging/README.md](packaging/README.md).

**Arch (AUR)** — two packages: [`whatly`](https://aur.archlinux.org/packages/whatly)
builds from the release source, [`whatly-bin`](https://aur.archlinux.org/packages/whatly-bin)
installs the prebuilt AppImage (no compilation).

```bash
yay -S whatly        # build from source
yay -S whatly-bin    # prebuilt
```

**openSUSE Tumbleweed** — a native `.rpm` (built against the distro's Qt, no
bundling) is attached to each [release](https://github.com/shakaran/whatly/releases).
There is also an Open Build Service recipe to publish it from your own OBS
project; see [packaging/obs/README.md](packaging/obs/README.md). Tumbleweed only:
Leap's Qt WebEngine is too old.

**Gentoo** — an ebuild (`net-im/whatly`) builds from source and can enable the
proprietary video codecs via the `qtwebengine` USE flag; see
[packaging/gentoo/README.md](packaging/gentoo/README.md).

Prebuilt binaries are attached to each [release](https://github.com/shakaran/whatly/releases);
otherwise [build from source](#build-from-source-linux).

### Windows

```
winget install shakaran.whatly
```

The winget package is updated by its community, usually a day or so after each
release. Or grab the `.msi` installer or the `.zip` from the latest
[release](https://github.com/shakaran/whatly/releases), or the artifact from the
**Windows Build** CI run. See [docs/WINDOWS_BUILD.md](docs/WINDOWS_BUILD.md) to
build it yourself.

#### Portable mode

Make a folder called `whatly-portable` next to `whatly.exe` (the one in the `.zip`),
or next to the AppImage on Linux. While it is there, Whatly keeps everything in it:
session, settings, dictionaries and logs. Without it, Whatly works as usual. To
bring your current session, use *Settings → Storage → Export profile* and import it
in the portable one.

- **Whoever has the folder can open your WhatsApp session.** The app lock does not
  encrypt it. Keep it on an encrypted drive, and if you lose it, unlink the device
  from your phone.
- Access keys stay in the folder, not in the computer's keyring.
- It does not start with the system. Qt and the system may still leave font and
  graphics caches on the computer, and an empty certificate store on Linux.
- Not on macOS, nor for the snap, the Flatpak or a system-wide install.

Free Windows code signing is provided by [SignPath.io](https://signpath.io),
with a certificate issued by the [SignPath Foundation](https://signpath.org).

<div align="center">
<img src="docs/img/card-windows.png" width="720" alt="Whatly runs on Windows too"/>
</div>

### macOS (experimental)

A `Whatly-<version>-macos.dmg` is attached to each
[release](https://github.com/shakaran/whatly/releases), built by the **macOS
Build** CI job. It is **unsigned**, so the first launch needs a right-click →
*Open* (or removing the quarantine flag). It has **not yet been validated at
runtime** — notifications, tray and calls in particular — so treat it as a
community-testing preview and please report back. Build it yourself with CMake +
Qt 6 exactly as on Linux.

### GPU acceleration

On Linux, Whatly runs Chromium with the GPU **disabled** by default. This avoids
a class of blank-window and crash-on-start bugs on some NVIDIA / Wayland / Flatpak
setups, at the cost of GPU-accelerated rendering. The easiest way to change this
is **Settings → Performance & Privacy**: turn GPU acceleration back on, ignore the
driver blocklist, or pick the workaround that fits your setup — no environment
variable needed (the change applies after a restart).

Before it opens the window, Whatly also checks that OpenGL works, and draws
without it if it does not: a missing or broken driver makes it slower, but it
opens. To skip the check and always draw without OpenGL, start it with
`WHATLY_SOFTWARE_RENDERING=1`. Setting `QT_QUICK_BACKEND`, `QSG_RHI_BACKEND` or
`QT_XCB_GL_INTEGRATION` yourself also skips it.

If you prefer, you can still drive Chromium directly with your own flags (a
**non-empty** value takes over the base flags completely; leave out
`--disable-gpu`):

```bash
QTWEBENGINE_CHROMIUM_FLAGS="--disable-translate --no-sandbox" whatly
```

### HiDPI &amp; display

On a HiDPI / 4K display where everything looks too small, set `QT_SCALE_FACTOR`.
Whatly mirrors it into WhatsApp Web's own scaling, so a single value enlarges
**both** the window chrome and the page:

```bash
QT_SCALE_FACTOR=1.5 whatly
```

To let WhatsApp Web run at your display's full refresh rate instead of Chromium's
default cap, set `WHATLY_MAX_FPS` to any non-zero value:

```bash
WHATLY_MAX_FPS=1 whatly
```

The **interface** font size (menus, dialogs, Settings — not the chat text) can
also be set from **Settings → Appearance → Interface font size**; for the chat
text itself, use the zoom.

## Command line options

<img src="docs/img/banner-cli.png" width="100%" alt="Command line"/>

Whatly comes with CLI support to interact with an already-running instance.
Run `whatly -h` to see them all.

```
Usage: whatly [options]

Options:
  -h, --help            Displays help on commandline options
  -v, --version         Displays version information
  -b, --build-info      Shows detailed current build information
  -w, --show-window     Show main window of a running instance
  -s, --open-settings   Open the Settings dialog in a running instance
  -l, --lock-app        Lock a running instance
  -i, --open-about      Open the About dialog in a running instance
      --open-scheduled  Open the scheduled-messages dialog in a running instance
  -t, --toggle-theme    Toggle dark/light theme in a running instance
  -r, --reload-app      Reload the app in a running instance
  -n, --new-chat        Open the new-chat prompt in a running instance
  -u, --unread          Print the current unread message count and exit
  -p, --profile <name>  Run as a separate account, in its own window
      --migrate-from <name> [--dry-run]
                        Copy settings and the logged-in session from a
                        previous install (e.g. the older "whatsie" build)
```

### Multiple accounts

Three independent ways to be signed in to more than one account:

- **Separate windows** — `whatly --profile=work` runs a wholly separate account
  with its own WhatsApp session, its own settings file and its own window. Run as
  many as you like side by side; launching the same profile again just raises the
  one already running. Without the flag, everything is exactly as before.
- **Tabs in one window** — click the **+** on the account tab bar to add another
  account inside the current window. Right-click a tab to rename or remove it. The
  tray icon's unread badge is the total across every tab.
- **Grid view** — show every in-window account at once in a tiled grid instead of
  one at a time. Toggle it from the tray menu (*Grid view* / *Tabbed view*) or
  with <kbd>Ctrl</kbd>+<kbd>G</kbd>; the choice is remembered.

<div align="center">
<img src="docs/img/card-accounts.png" width="380" alt="Multiple accounts"/>
<img src="docs/img/card-profiles.png" width="380" alt="Separate profiles"/>
</div>

## Languages

The interface follows your system locale and can be changed in
**Settings → General settings → Interface language** (takes effect after a
restart). 91 languages ship with the app.

> **Translation quality varies.** `it_IT` was translated by a human. Portuguese
> (Portugal) and seven European languages added since — Catalan, Romanian,
> Swedish, Galician, Danish, Norwegian Bokmål and Greek — were translated string
> by string rather than bulk-machine-translated, but still have not had a
> native-speaker review. The remaining languages were machine-generated without
> review and will contain mistakes. Corrections are very welcome and need no
> C++ — see [docs/TRANSLATIONS.md](docs/TRANSLATIONS.md).
>
> This covers Whatly's own interface only. The language of the chats comes from
> WhatsApp Web and cannot be changed here.

<div align="center">
<img src="docs/img/card-spellcheck.png" width="720" alt="Multi-language spell checker"/>
</div>

## Keyboard shortcuts

Whatly's own shortcuts. The same list is available in the app under
**Settings → Global shortcuts → Show shortcuts**.

<div align="center">
<img src="docs/img/card-shortcuts.png" width="720" alt="Keyboard shortcuts"/>
</div>

| Shortcut | Action |
|---|---|
| <kbd>Ctrl</kbd>+<kbd>N</kbd> | New chat |
| <kbd>Ctrl</kbd>+<kbd>P</kbd> | Settings |
| <kbd>Ctrl</kbd>+<kbd>T</kbd> | Toggle light/dark theme |
| <kbd>Ctrl</kbd>+<kbd>L</kbd> | Lock the app |
| <kbd>Ctrl</kbd>+<kbd>W</kbd> | Minimize to tray |
| <kbd>Ctrl</kbd>+<kbd>Q</kbd> | Quit |
| <kbd>F5</kbd> | Reload |
| <kbd>F11</kbd> | Toggle fullscreen |
| <kbd>Ctrl</kbd>+<kbd>+</kbd> / <kbd>-</kbd> | Zoom in / out |
| <kbd>Ctrl</kbd>+<kbd>0</kbd> | Reset zoom |

> **WhatsApp Web has its own shortcuts too** — for searching, starting a chat,
> marking as unread and so on. Those come from WhatsApp itself, not from
> Whatly, so they will never show up in the list above; they simply work inside
> the app as they do in a browser.

## Build from Source (Linux)

<img src="docs/img/banner-build-linux.png" width="100%" alt="Build from source — Linux"/>

### Requirements
 - git, ninja-build
 - **cmake >= 3.24**, or **>= 4.0** if the bundled `libnotify-qt` submodule has
   to be built — that happens whenever `notify-qt6` is not installed as a system
   package, and the submodule itself requires CMake 4.0
 - **Qt6 >= 6.10** (qt6-base-dev, qt6-webengine-dev, qt6-positioning-dev)
 - C++17 compiler (GCC 7+, Clang 5+)
 - libx11-dev

> **Qt 6.10 is a hard floor.** Debian 13, Ubuntu 24.04 and Linux Mint 22.x still
> ship Qt 6.4, which will not work: the code needs `QWebEnginePermission`
> (Qt 6.8+), and WhatsApp Web refuses to load in the older Chromium those builds
> bundle. On those distributions, install a newer Qt with the official
> [Qt online installer](https://www.qt.io/download-qt-installer) (select the
> **Qt WebEngine** and **Qt Positioning** modules) and point CMake at it with
> `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.10.0/gcc_64`.

### Install dependencies

**Ubuntu/Debian:**
```bash
sudo apt-get install cmake ninja-build qt6-base-dev qt6-webengine-dev \
    qt6-positioning-dev libx11-dev build-essential
```

**Fedora:**
```bash
sudo dnf install cmake ninja-build qt6-qtbase-devel qt6-qtwebengine-devel \
    qt6-qttools-devel libX11-devel gcc-c++
```

**Arch Linux:**
```bash
sudo pacman -S cmake ninja qt6-base qt6-webengine qt6-positioning
```

### Build & run

The project uses CMake (with the Ninja generator) and bundles `libnotify-qt`
as a git submodule, so remember to initialise submodules after cloning.

```bash
git clone https://github.com/shakaran/whatly.git
cd whatly
git submodule update --init --recursive

# Configure and build (Release)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel

# Run
./build/whatly
```

### Install (optional)

The install prefix is baked in at configure time, so set
`CMAKE_INSTALL_PREFIX` when configuring, then install.

```bash
# Install into your home (no sudo, ~/.local/bin is usually on PATH)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$HOME/.local"
cmake --build build --parallel
cmake --install build

# OR install system-wide to /usr (needs sudo)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build --parallel
sudo cmake --install build
```

> **Coming from the older WhatSie build?** Your settings and logged-in session
> are copied over automatically on first run. If anything is missed,
> `whatly --migrate-from=whatsie` (add `--dry-run` to preview) does it by hand.

### Troubleshooting

<img src="docs/img/banner-troubleshooting.png" width="100%" alt="Troubleshooting"/>

| Problem | Solution |
|---------|----------|
| Something looks wrong or is slow, and you do not know why | Quit Whatly and start it with `whatly --safe-mode`: no GPU, custom CSS, addons, themes or spell checking, and your settings stay as they are. If the problem goes away, one of those is the cause. |
| Typing is slow or scrolling is jerky | Turn on *Settings → Performance → Collect performance diagnostics*, use the chat for a minute and press *Copy diagnostics* or *Report a Bug*. It records times, never what you type. |
| A received video does not play | Press *Open with the system player*. See [`docs/MEDIA_CODECS.md`](docs/MEDIA_CODECS.md). |
| CMake not found | `sudo apt install cmake` |
| `Qt 6.10 or newer is required` (distro ships Qt 6.4) | Install a newer Qt with the [Qt online installer](https://www.qt.io/download-qt-installer) and configure with `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.10.0/gcc_64`. |
| `libnotify-qt submodule requires CMake 4.0` | Install `notify-qt6` from your distribution (the submodule is then not built), or upgrade CMake. |
| Qt6 not found | `sudo apt install qt6-base-dev qt6-webengine-dev` (or `export CMAKE_PREFIX_PATH=/usr/lib/cmake/Qt6`) |
| Ninja not found | `sudo apt install ninja-build` |
| `notify-qt` submodule missing | `git submodule update --init --recursive` |
| Permission denied on install | Reconfigure with `-DCMAKE_INSTALL_PREFIX=$HOME/.local` (no sudo) |
| Can't send MP4 videos ("not supported") | The portable AppImage/`.deb` use a Qt WebEngine without the proprietary H.264/AAC codecs. Photos and WebM/VP9 work; for MP4, build against a codec-enabled system Qt. See [`docs/MEDIA_CODECS.md`](docs/MEDIA_CODECS.md). |
| Videos do not play, download or send on Fedora (native RPM) | Enable [RPM Fusion Free](https://rpmfusion.org/Configuration), run `sudo dnf install --refresh libavcodec-freeworld` and restart Whatly. See [`docs/MEDIA_CODECS.md`](docs/MEDIA_CODECS.md). |
| Microphone or camera not working for calls (Snap) | Connect the Snap interfaces (`camera`, `audio-record`, `hardware-observe`, `mount-observe`, `network-observe`), enable `MediaAudioCapture`, `MediaVideoCapture`, and `MediaAudioVideoCapture` in **Settings \| Feature Permissions**, then fully quit Whatly (including the tray icon) and reopen it. |

For detailed build instructions, see [`docs/BUILD_QUICK_REFERENCE.md`](docs/BUILD_QUICK_REFERENCE.md)
and [`docs/CMAKE_MIGRATION.md`](docs/CMAKE_MIGRATION.md).

### Running the tests

There is a [QtTest](tests/) suite covering the headless parts of the app — the
helpers, the injected-script generators, the scheduled-message queue, the sun
calculations, identicons, palettes, dictionary resolution and the About/Rate
screens' assets. It is off by default and builds without the main window, so it
is quick and runs headless:

```bash
cmake -B build -DWHATLY_TESTS=ON
cmake --build build --target tst_ui_assets tst_logic
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

It runs in CI on every push (`.github/workflows/tests.yml`).

**Coverage.** With `gcovr` installed, `tools/coverage.sh` builds the suite
instrumented, runs it and writes an HTML report of the whole app, without the
third-party code. The only thing deliberately excluded there is one modal error dialog
that blocks on user interaction and so can't run headless (marked with a
`GCOVR_EXCL` comment).

**Integration coverage.** `tools/integration.sh` drives the real,
coverage-instrumented binary headless — the CLI, app bootstrap, the main window,
the Qt WebEngine setup (it loads the QR/link page) and the dialogs reachable over
the single-instance IPC — under a throwaway `HOME`, without logging in. An
in-process `tst_settings` also builds the whole app to drive every control of
`SettingsWidget` and the main window, offline and without a session. In CI it has
a job of its own that tells and does not block. Combined with the unit tests this
brings whole-app line coverage to ~65% (`src/main.cpp` 0% → ~79%,
`settingswidget.cpp` → ~82%). It
cannot go much higher: the rest is Qt WebEngine internals and the chat/messaging
features, which are gated behind a real WhatsApp session that a headless CI
cannot provide.

**Performance.** `tools/perf_check.py --old OLD --new NEW` compares start-up time,
memory and idle CPU of two builds on the QR page (Linux, under `xvfb-run` and
`dbus-run-session`). After each release CI runs it against the previous one and
warns if something is clearly worse.

## Build from Source (Windows)

<img src="docs/img/banner-build-windows.png" width="100%" alt="Build on Windows"/>

### Requirements
 - Windows 10 or later
 - Visual Studio 2022 with the "Desktop development with C++" workload
   (MSVC is required — Qt WebEngine does not support MinGW)
 - Qt 6.10+ for MSVC 64-bit, with the Qt WebEngine, Qt WebChannel and
   Qt Positioning modules
 - git, cmake >= 3.24

### Build & run

```bat
git clone https://github.com/shakaran/whatly.git
cd whatly
cmake -G "Visual Studio 17 2022" -A x64 -B build -DCMAKE_PREFIX_PATH=C:\Qt\6.10.0\msvc2022_64
cmake --build build --config Release
C:\Qt\6.10.0\msvc2022_64\bin\windeployqt.exe build\Release\whatly.exe
build\Release\whatly.exe
```

For detailed instructions, see [docs/WINDOWS_BUILD.md](docs/WINDOWS_BUILD.md).
Every push is also compile-checked on Windows by the **Windows Build** GitHub
Actions workflow, which uploads a ready-to-run build as an artifact.

## Credits & license

<img src="docs/img/banner-credits.png" width="100%" alt="Credits and license"/>

Whatly is an MIT-licensed fork of **[WhatSie](https://github.com/keshavbhatt/whatsie)**
by **Keshav Bhatt** ([ktechpit.com](http://ktechpit.com)); all upstream copyright
and authorship is preserved. The fork is maintained by
**[Ángel Guzmán Maeso](https://shakaran.net)**.

**Contributions.** Some features build on work by
**[Gert Bolten Maizonave](https://github.com/gbmaizol)** (`gbmaizol`),
contributed as pull requests to upstream WhatSie: identifying the app in the
phone's linked-devices list
([#324](https://github.com/keshavbhatt/whatsie/pull/324)), the fix for the dark
theme resetting across restarts
([#326](https://github.com/keshavbhatt/whatsie/pull/326)), and Windows support
([#321](https://github.com/keshavbhatt/whatsie/pull/321)).

Released under the [MIT License](LICENSE). Not affiliated with WhatsApp or Meta;
"WhatsApp" is a trademark of its respective owner.

## Support the project

<img src="docs/img/banner-support.png" width="100%" alt="Support the project"/>

Whatly is free and MIT-licensed, developed in spare time. If it is useful to you,
a sponsorship or a one-off tip keeps it maintained — and directly funds new
features and packaging.

<div align="center">

[![Sponsor on GitHub](https://img.shields.io/badge/Sponsor-GitHub-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/shakaran)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white)](https://ko-fi.com/shakaran)
[![Wise](https://img.shields.io/badge/Wise-Donate-9FE870?style=for-the-badge&logo=wise&logoColor=163300)](https://wise.com/pay/me/angelg1148)
[![PayPal](https://img.shields.io/badge/PayPal-Donate-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/shakaran)

</div>
