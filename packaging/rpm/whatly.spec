Name:           whatly
Version:        7.9.4
# Reference system-Qt spec for downstream packagers; the release itself builds
# the native rpm from packaging/obs/whatly.spec. Release kept at 0 to match it
# (both are the system-Qt "whatly"), so this never looks newer than, or collides
# with, the published packages — the portable rpm is a separate "whatly-bundle".
# See #67.
Release:        0%{?dist}
Summary:        Feature-rich WhatsApp Web client based on Qt WebEngine

License:        MIT
URL:            https://github.com/shakaran/whatly
# The GitHub archive does NOT include the libnotify-qt submodule. For COPR,
# point Source0 at a tarball that bundles submodules (e.g. produced by
# `git archive` after `git submodule update --init`, or a release asset), or
# ensure a system notify-qt6 is available so CMake skips the submodule.
Source0:        %{url}/archive/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  cmake >= 3.24
BuildRequires:  ninja-build
BuildRequires:  gcc-c++
BuildRequires:  cmake(Qt6Core)
BuildRequires:  cmake(Qt6Widgets)
BuildRequires:  cmake(Qt6WebEngineWidgets)
BuildRequires:  cmake(Qt6WebChannel)
BuildRequires:  cmake(Qt6Positioning)
BuildRequires:  cmake(Qt6DBus)
BuildRequires:  cmake(Qt6Svg)
BuildRequires:  qt6-qttools-devel
BuildRequires:  qt6-qtwebengine-devel
BuildRequires:  libX11-devel
BuildRequires:  libxcb-devel
Requires:       qt6-qtwebengine
# Noto Sans covers the scripts Qt otherwise warns about (qt.text.font.db). Weak
# dep: the app runs without it, and dnf pulls it in by default.
Recommends:     google-noto-sans-fonts

%description
Whatly gives WhatsApp Web a native desktop window with system-tray integration,
desktop notifications, chat themes, a privacy blur, an app lock, a multi-language
spell checker and multiple accounts. It is an MIT-licensed fork of WhatSie and is
not affiliated with WhatsApp or Meta.

%prep
%autosetup -n %{name}-%{version}

%build
%cmake -GNinja -DCMAKE_BUILD_TYPE=Release
%cmake_build

%install
%cmake_install

%files
%license LICENSE
%doc README.md CHANGELOG.md
%{_bindir}/whatly
%{_datadir}/applications/net.shakaran.whatly.desktop
%{_datadir}/icons/hicolor/*/apps/net.shakaran.whatly.*
%{_metainfodir}/net.shakaran.whatly.appdata.xml
# The share/whatly dir is intentionally not shipped: it would only hold bundled
# spell-check bdic dictionaries, and the package bundles none now that the app
# fetches the system language on first run (#110). Build with
# -DWHATLY_BUNDLE_DICTIONARIES=en_US (or another set) to bundle some, and add
# %%{_datadir}/whatly/ back here if you do.

%changelog
* Sat Jan 02 2027 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.9.4-1
- Add Appearance toggles to hide Status, Channels, Communities, and Meta AI in
  WhatsApp Web's sidebar (#156), translated across 66 interface languages.
- Allow MCP read_messages to fetch older history with the before parameter.
- Preserve line breaks when sending by contact or group name.
- Call QSettings::sync() explicitly on language change and shutdown (#153).

* Fri Dec 25 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.9.3-1
- Open without OpenGL when the graphics driver is missing or does not work.
- Restart now and start with the system work in the AppImage.
- The AppImage says its name, version and architecture in its .desktop file.
- The .deb and the bundled .rpm ask for every library that they need.

* Thu Dec 24 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.9.2-1
- Start on systems without libOpenGL, which the fix in 7.9.1 did not achieve.

* Thu Dec 24 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.9.1-1
- Start on systems without libOpenGL: the .deb, the AppImage and the bundled
  .rpm asked for it without using it.

* Thu Dec 24 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.9.0-1
- Turn voice notes into text on this computer, with nothing sent anywhere.
- Search all the exported chats at once, export several chats, and list the
  chats waiting for a reply and the unread ones of every account.
- Mark as read and remind later from a notification, and open in the system
  player the videos that cannot be played.
- Encrypt the profile backup and keep the access keys in the system keyring.
- Add an optional MCP server, new message events in the local API, portable
  mode, sorted downloads and per-account themes (#146).
- Improve screen reader support and right-to-left languages.
- Fix screen sharing in calls (#148), documents sent with --send --file,
  scheduled messages that failed, and a crash on exit.

* Sun Dec 06 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.8.0-1
- Expand interface translations from 30 to 91 languages.
- Add non-blocking disconnect banner, draft preservation across watchdog reloads,
  and 30-day WebEngine cache auto-cleanup.
- Add built-in screenshot/image annotator, screen-lock-linked DND and Auto-Reply,
  and per-account accent color and notification sound.
- Add Command Palette async chat quick-switcher, Linux MPRIS2 D-Bus media
  controls, dynamic saved-reply placeholders, and deep-link support (#132).

* Tue Dec 01 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.6.7-1
- Cap default user agent at Chrome 130 so calls work on Qt 6.11 (#97, #128).
- Collapsed chat strip improvements: draw all notices, fix dismiss cross,
  keep scrollbar gutter on short lists, and measure the chat pane on return
  from Calls (#127, #140, #141).
- Re-register tray icon on Cinnamon when forgotten (#125), keep watchdog
  retrying when a reload stalls (#126), and avoid rotating logs from secondary
  instances (#124).
- Query ListShortcuts before BindShortcuts on XDG GlobalShortcuts portal (#145),
  fix "Open Download directory" fallback (#143), exclude non-conversation
  entries from unread badge count (#135), and document Snap call permissions (#142).

* Sat Oct 10 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.6.6-1
- English can be chosen as the interface language; it was missing from the
  picker (#120, by gbmaizol).

* Sat Sep 26 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.6.5-1
- WhatsApp's "Refresh to update" notice is handled in the collapsed chat list
  whenever it appears, not only after a manual expand and collapse; the filter
  row is no longer mistaken for that notice (#117, by gbmaizol).

* Sun Sep 13 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.6.4-1
- The colour tray icon is sharp on HiDPI too: rendered from the scalable app
  logo and composed at up to 256px instead of upscaling a 64px raster (#112).
- New optional "Red count on the monochrome icon" setting draws the unread
  count in red on the monochrome tray icon; off by default (#112).

* Sat Sep 12 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.6.3-1
- The taskbar icon is sharp again while there are unread messages: the unread
  badge is composited over the high-resolution app icon instead of the 64px tray
  artwork a HiDPI panel had to upscale (#112).

* Sat Sep 12 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.6.2-1
- Eight new interface languages, taking the total to 30: Portuguese (Portugal),
  Catalan, Romanian, Swedish, Galician, Danish, Norwegian Bokmål and Greek.
- A manual "Check for updates" action in the tray menu and the command palette
  that forces a check and reports the result either way (#114).
- Sharper taskbar icon on portable and HiDPI setups: a 512px size, the scalable
  SVG on the window icon, and Wayland's xdg-toplevel-icon (#112).

* Tue Sep 08 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.6.1-1
- Settings are no longer lost on every launch (a 7.6.0 regression): the app and
  organization names are set before the first setting is read, so the settings
  store is scoped correctly again. Expected to also resolve the 100% CPU restart
  hang (#98).

* Tue Sep 08 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.6.0-1
- The AppImage self-update verifies the new image's signature before restarting
  and rolls back a tampered one (#85); the restart no longer risks a 100% CPU
  hang, using posix_spawn instead of forking (#98).
- "Link with phone number" can be made to work: the browser name reported while
  linking is now configurable (#43). A global boss key (Ctrl+Alt+H) hides every
  window at once.
- Flatpak moves off the end-of-life KDE 6.9 runtime to 6.10 (#111); "Find in
  chats" is reachable from the command palette.

* Mon Sep 07 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.5.0-1
- A fresh install fetches the system language's spell-check dictionary on first
  run and bundles none, so a non-English user gets their own language instead of
  a bundled en_US (#110). Packages no longer ship share/whatly.
- The release pipeline can sign the AppImage when a key is configured (#85).
- WhatsApp's "Refresh to update" notice no longer wrecks the collapsed chat list
  (#109). Dictionary licenses are documented in src/dictionaries/LICENSES.md.

* Sun Sep 06 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.4.0-1
- Settings can be opened without a system tray (a gear appears in the page when
  none is available, #103); the app icon is sharp in the task bar again (#105).
- Auto-reload recovers when WhatsApp Web's module loader collapses on a flaky
  network (#43); with the custom window frame on, older messages load again when
  switching chats (#104).
- The "no H.264 codecs" notice now also explains greyed-out voice/video calls
  (#97).
- Scheduled messages send in any language; HD sending works without per-image
  nagging; smoother wheel scrolling; opt-in scroll diagnostics; Windows
  spell-check fix. See CHANGELOG.md.

* Sun Aug 23 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.3.1-1
- The NVIDIA-on-Wayland fix no longer forces XCB where Wayland renders fine; it
  relaunches on XCB only if the backing store actually fails (#84).
- The "storage bucket persistence denied" console error is gone and the OpenType
  font-fallback log spam is quieted.
- The Windows/macOS codec notice no longer names a package that does not exist
  and offers a real way through (#93).
- Under the hood: unit-test coverage raised to ~90%, with OpenSSF Scorecard and
  Codecov added. See CHANGELOG.md.

* Sat Aug 15 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.3.0-1
- Settings gains a live search box that filters the page to what matches (#39),
  and its language names, restart state and wheel handling are fixed.
- Two new interface languages, Bengali and Urdu, for 22 in total.
- AppImage can update itself in place via appimageupdatetool (#85); XCB is used
  on proprietary NVIDIA + Wayland so the window is not blank (#84); a stuck media
  download now explains itself. Many diagnostics and tray fixes. See CHANGELOG.md.

* Thu Aug 13 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.2.2-1
- Fix the "update available" notification doing nothing on click on KDE/Linux:
  it now goes through libnotify with an "Open" action like message
  notifications (#74).
- Fix the spell-check language box flashing and closing on the first click; the
  list now opens and stays open every time (#75). See CHANGELOG.md.

* Thu Aug 13 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.2.1-1
- Windows: point releases now also ship a small update patch (.msp) built
  against the minor's x.y.0 installer, so an existing install updates by a couple
  of megabytes instead of the whole ~140 MB download (#71). Qt is pinned per
  minor so the patch stays small. Packaging/CI hardening for the Windows and
  Linux artifact builds. See CHANGELOG.md.

* Wed Aug 12 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.2.0-1
- AI (local Ollama or any OpenAI-compatible endpoint): one-click tone rewrites
  (formal/friendlier/shorter), an unread-chats digest, and reply reminders that
  reopen the chat when due; manual Do Not Disturb with quick durations.
- Reliability: session-backup restores a linked account after a corrupt/wiped
  profile (no re-link), Service Worker cache auto-recovery, and a low-disk
  warning that offers to move the data folder before a full disk corrupts it.
- Spell-check: switch the active language mid-sentence (Ctrl+Alt+S / tray).
- Packaging & fixes: MSVC runtime in the Windows .msi/.zip (#68), per-install
  update advice (#70), Settings wheel scope (#72), rpm icons/metainfo/strip and
  a renamed whatly-bundle portable rpm (#67). See CHANGELOG.md.

* Mon Aug 11 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.1.0-1
- Spell-check dictionaries are downloadable per language (#46): packages bundle a
  minimum and fetch the rest on demand, verified by SHA-256; Esperanto included.
- Resize the custom window frame from every edge/corner (#49); unread badge is
  configurable and read from WhatsApp's own store (#65/#66); collapsed chat list
  shows unread counts (#50); no window is treated as the main one (#55); the
  running version is shown in the window (#61); many account/window fixes.
- Noto Sans pulled in by the packages; clearer message when WhatsApp Web fails to
  load (#43); codec notice points at the Flatpak (#59). See CHANGELOG.md.

* Mon Aug 03 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 7.0.0-1
- Major feature release: built-in AI assistant (any OpenAI-compatible endpoint,
  with a one-click local-Ollama helper), inline translation, chat/media export,
  undo-send, reply from notifications, a quick-compose overlay, VIP/muted
  notification contacts, a recent-unread tray submenu, suspend-inactive-accounts.
- Native Wayland in the portable builds (#8/#36); progress bar for dropped
  attachments; Flatpak drag-and-drop from Pictures/Videos/Documents/Music (#32);
  correct app logo on KDE notifications (#38); runtime notice when the build
  lacks proprietary codecs (#34).
- Security: App Lock blocks sending while locked (#41); passcode stored as a
  salted PBKDF2-SHA256 hash, not reversible Base64 (#42).
- Four more languages (fa, uk, vi, zh_TW), 20 total; openSUSE and Gentoo
  packages. See CHANGELOG.md.

* Fri Jul 31 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.8.4-1
- New "Font hinting" option under Settings > Performance
  (Automatic/None/Slight/Medium/Full), mapped to Chromium's
  --font-render-hinting, for when text looks heavy or uneven (#37).
  See CHANGELOG.md.

* Fri Jul 31 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.8.3-1
- Drag and drop reads real paths directly and only uses the FileTransfer portal
  in the Flatpak sandbox (#34); no more HD-quality dialog loop on sub-HD
  attachments (#34); chat themes recolour the message-options fade (#35).
  See CHANGELOG.md.

* Thu Jul 30 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.8.2-1
- Add spell-check dictionaries without repacking: Whatly mirrors the bundled
  dictionaries into a writable user folder and picks up any .bdic dropped there
  (#24). See CHANGELOG.md.

* Thu Jul 30 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.8.1-1
- Open WhatsApp group invite links (#186); sound for new-message notifications
  with a "Play sound" toggle (#120); the call "Move to new window" popout opens
  in its own Whatly window and voice/video calls work out of the box; each
  account tab shows the WhatsApp Web version in its tooltip. See CHANGELOG.md.

* Tue Jul 28 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.8.0-1
- Collapse the chat list to a strip of profile pictures (#25); "Restart now"
  button and tray-brings-window-to-front (#27); optional account strip and a
  hide-the-title-bar option (#26); Esperanto as a 16th language (#29); drag and
  drop attachments now work in the Flatpak via the FileTransfer portal (#32); no
  more endless render-crash dialog loop (#28); AUR packaging (#30); see
  CHANGELOG.md
* Tue Jul 28 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.7.2-1
- Drag and drop files onto the window to send them as attachments, any file type
  (#285); see CHANGELOG.md
* Tue Jul 28 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.7.1-1
- Windows releases now ship a proper .msi installer alongside the portable zip;
  softened the monochrome tray icon outline so it is not noticeable on a dark
  panel (#14); see CHANGELOG.md
* Mon Jul 27 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.7.0-1
- Lower idle memory: V8 starts in optimize-for-size mode by default, with a
  Settings toggle and a JS heap limit (#15); monochrome tray icon now applies
  with no unread messages (#14); adding a second account is discoverable
  (account bar + tray "Add account…"); never strand the window when the tray
  icon is hidden (#13); Windows build/start-up fixes (#18, #19); the test suite
  no longer writes into the real settings (#23); see CHANGELOG.md
* Sun Jul 26 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.6.0-1
- Send from the command line and a local HTTP API (text, media, templates; to a
  number or a contact/group by name); Cloud API backend and webhooks; auto-reply
  rules; multi-window account tabs with detachable windows and a grid view (#10);
  zoom buttons in WhatsApp's sidebar; fix a start-up crash on newer distros by
  bundling the NSS PKCS#11 modules (#11, #12); see CHANGELOG.md
* Fri Jul 24 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.5.0-1
- Recover from a start-up GPU/GL crash (safe-rendering fallback + Chromium
  logging), settings reorganised into collapsible sections, emoji skin-tone
  fix, HD photos on receive, on-screen notification popup, consistent download
  paths, Windows tray hide-when-frontmost; see CHANGELOG.md
* Mon Jul 20 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.4.0-1
- Command palette, Do-Not-Disturb + keyword rules, recurring schedules and
  reminders, update checker, storage/shortcut management, profile backup,
  lock-on-screen-lock, screen sharing, focus mode, saved replies; see
  CHANGELOG.md
* Mon Jul 20 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.3.0-1
- Performance/privacy engine controls, network proxy, portal notifications,
  custom JS addons + per-account CSS/JS, grid view, setup wizard, optional
  custom window frame; see CHANGELOG.md
* Sat Jul 19 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.2.1-1
- Automatic-theme crash fix, graceful SIGTERM, quieter terminal, About icons,
  and a unit-test suite; see CHANGELOG.md
* Sat Jul 18 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.2.0-1
- Taskbar unread badge, interface font size, auto-reload on crash, HiDPI scaling,
  dictionary-subset build option, optional SignPath signing; see CHANGELOG.md
* Sat Jul 18 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.1.1-1
- High-resolution native notification icon (issue #2); see CHANGELOG.md
* Thu Jul 16 2026 Ángel Guzmán Maeso <angel@guzmanmaeso.com> - 6.0.0-1
- Initial Whatly package (rebrand of WhatSie); see CHANGELOG.md
