# Gentoo overlay

This directory is a small Gentoo overlay providing the `net-im/whatly` ebuild.
Gentoo installs from source, so there is no binary release: this is a recipe
Portage uses to build Whatly against your system Qt.

## Use it as a local overlay

The overlay lives in `packaging/gentoo/`, not at the root of the repository, so
Portage cannot sync the Whatly repository directly (`eselect repository add` and
`sync-type = git` will not find it). Copy the directory instead:

```bash
git clone --depth 1 https://github.com/shakaran/whatly.git
sudo mkdir -p /var/db/repos/whatly /etc/portage/repos.conf
sudo cp -r whatly/packaging/gentoo/. /var/db/repos/whatly/

sudo tee /etc/portage/repos.conf/whatly.conf <<'EOF'
[whatly]
location = /var/db/repos/whatly
auto-sync = no
EOF
```

Then accept the live ebuild, which has no keywords, and install it:

```bash
sudo mkdir -p /etc/portage/package.accept_keywords
echo '=net-im/whatly-9999 **' | sudo tee /etc/portage/package.accept_keywords/whatly
sudo emerge --ask =net-im/whatly-9999
```

To update later, run the same `emerge` command again: it fetches the latest
commit. Copy the directory again only when the ebuild itself changes.

## MP4 / H.264 video

Sending MP4 video needs the proprietary codecs in Qt WebEngine. Enable them:

```bash
echo 'dev-qt/qtwebengine proprietary-codecs' | sudo tee -a /etc/portage/package.use/whatly
sudo emerge --ask --changed-use dev-qt/qtwebengine
```

Photos and WebM/VP9 video work without it. See [`../../docs/MEDIA_CODECS.md`](../../docs/MEDIA_CODECS.md).

## notify-qt6

Gentoo has no `notify-qt6` package, and you do not need one. Whatly bundles the
library as the `libnotify-qt` git submodule and builds it when no system
`notify-qt6` is found.

Only the `-9999` ebuild fetches that submodule. The versioned ebuild downloads
GitHub's source archive, which leaves submodules out, so it stops with
`notify-qt6 package not found`. Use `-9999` for now.

## Publishing

The maintained way to share this with other Gentoo users is to submit
`net-im/whatly` to [GURU](https://wiki.gentoo.org/wiki/Project:GURU) (the Gentoo
user repository) or to host it as a dedicated overlay. This directory is the
ready-to-adapt source for either.

> Status: this ebuild is provided best-effort and has not yet been proofed on a
> live Gentoo box; test with `pkgcheck`/`repoman` before publishing.
