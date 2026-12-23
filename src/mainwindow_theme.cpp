// Light and dark: the window, the system preference, and the page.
#include "mainwindow.h"

#include "accounttabbar.h"
#include "chattheme.h"
#include "common.h"
#include "settingsmanager.h"
#include "theme.h"
#include "webview.h"

#include <QStyleFactory>
#include <QStyleHints>
#include <QWebEnginePage>
#include <QWidget>

#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDBusVariant>
#endif

// ── Theme ─────────────────────────────────────────────────────────────────────

// Follow the desktop's own light/dark preference (GNOME's colour-scheme toggle,
// KDE's, the freedesktop appearance portal — Qt surfaces them all through
// QStyleHints::colorScheme). Enabled by a setting; when on, it overrides the
// manual theme and the sunrise/sunset switcher, and re-applies the moment the
// system preference changes.
// The desktop's light/dark preference, as "dark"/"light", or empty when it
// cannot be determined. The freedesktop appearance portal is the source of
// truth and works on GNOME and KDE alike (color-scheme: 1 = dark, 2 = light);
// QStyleHints is only a fallback, because on GNOME without a Qt platform theme
// it does not track the setting at all (measured: it stayed "Light" with the
// system in dark).
static QString desktopColorScheme() {
#ifdef Q_OS_LINUX
  QDBusInterface portal(QStringLiteral("org.freedesktop.portal.Desktop"),
                        QStringLiteral("/org/freedesktop/portal/desktop"),
                        QStringLiteral("org.freedesktop.portal.Settings"),
                        QDBusConnection::sessionBus());
  if (portal.isValid()) {
    // portal Settings.Read returns a variant that GNOME nests inside another
    // variant, so unwrap QDBusVariant until a plain value is left — otherwise
    // every read looks empty and the whole thing silently falls back to Qt
    // (which does not track the setting here at all).
    const auto read = [&](const QString &ns) -> QVariant {
      QDBusReply<QVariant> reply = portal.call(
          QStringLiteral("Read"), ns, QStringLiteral("color-scheme"));
      if (!reply.isValid())
        return QVariant();
      QVariant v = reply.value();
      while (v.canConvert<QDBusVariant>())
        v = v.value<QDBusVariant>().variant();
      return v;
    };

    // GNOME's own key first, as a string. The standard appearance namespace is
    // stuck reporting "light" on at least one GNOME here (measured), while this
    // one tracks the setting correctly. Reading through the portal, not
    // gsettings, keeps it working inside a flatpak/snap sandbox.
    const QString gnome = read(QStringLiteral("org.gnome.desktop.interface")).toString();
    if (gnome == QLatin1String("prefer-dark"))
      return QStringLiteral("dark");
    if (gnome == QLatin1String("prefer-light"))
      return QStringLiteral("light");
    // "default" or absent → try the standard namespace.

    // The cross-desktop standard (KDE and a healthy GNOME): 1 = dark, 2 = light.
    const QVariant fdo = read(QStringLiteral("org.freedesktop.appearance"));
    if (fdo.isValid()) {
      const uint scheme = fdo.toUInt();
      if (scheme == 1)
        return QStringLiteral("dark");
      if (scheme == 2)
        return QStringLiteral("light");
    }
  }
#endif
  switch (qApp->styleHints()->colorScheme()) {
  case Qt::ColorScheme::Dark:
    return QStringLiteral("dark");
  case Qt::ColorScheme::Light:
    return QStringLiteral("light");
  default:
    return QString();
  }
}

void MainWindow::applySystemThemeIfEnabled() {
  if (!SettingsManager::instance()
           .settings()
           .value("followSystemTheme", false)
           .toBool())
    return;

  const QString theme = desktopColorScheme();
  if (theme.isEmpty()) // no preference exposed; leave the theme as it is
    return;
  if (SettingsManager::instance().settings().value("windowTheme").toString() ==
      theme)
    return;

  SettingsManager::instance().settings().setValue("windowTheme", theme);
  updateWindowTheme();
  updatePageTheme();
  if (m_settingsWidget)
    m_settingsWidget->refresh();   // keep the theme combo in step
}

#ifdef Q_OS_LINUX
void MainWindow::onPortalSettingChanged(const QString &nspace,
                                        const QString &key,
                                        const QDBusVariant &value) {
  Q_UNUSED(value);
  // Either namespace's color-scheme change is worth re-checking — GNOME emits on
  // org.gnome.desktop.interface, KDE on org.freedesktop.appearance.
  if (key == QLatin1String("color-scheme") &&
      (nspace == QLatin1String("org.freedesktop.appearance") ||
       nspace == QLatin1String("org.gnome.desktop.interface")))
    applySystemThemeIfEnabled();
}
#endif

void MainWindow::updateWindowTheme() {
  qApp->setStyle(QStyleFactory::create(SettingsManager::instance()
                                           .settings()
                                           .value("widgetStyle", "Fusion")
                                           .toString()));
  const QString globalTheme = SettingsManager::instance()
                                  .settings()
                                  .value("windowTheme", "light")
                                  .toString();
  const QString activeId =
      (m_activeAccount >= 0 && m_activeAccount < m_accounts.size())
          ? m_accounts[m_activeAccount].id
          : QString();
  const bool dark =
      AccountIdentity::effectiveTheme(activeId, globalTheme) == "dark";
  qApp->setPalette(dark ? Theme::getDarkPalette() : Theme::getLightPalette());
  auto styleForTheme = [](bool isDark) {
    return isDark ? QStringLiteral("QWebEngineView{background:rgb(17, 27, 33);}")
                  : QStringLiteral("QWebEngineView{background:#F0F0F0;}");
  };
  auto bgForTheme = [](bool isDark) {
    return isDark ? QColor(17, 27, 33) : QColor(240, 240, 240);
  };

  m_webEngine->setStyleSheet(styleForTheme(dark));
  if (m_webEngine->page())
    m_webEngine->page()->setBackgroundColor(bgForTheme(dark));

  // And every other account: in grid view they are all on screen at once, so a
  // theme change that reached only the current one left the rest of the tiles
  // sitting on the old background.
  for (const Account &account : m_accounts) {
    if (!account.view || account.view == m_webEngine)
      continue;
    const bool accDark =
        AccountIdentity::effectiveTheme(account.id, globalTheme) == "dark";
    account.view->setStyleSheet(styleForTheme(accDark));
    if (pageOf(account))
      pageOf(account)->setBackgroundColor(bgForTheme(accDark));
  }

  for (QWidget *w : findChildren<QWidget *>())
    w->setPalette(qApp->palette());

  setNotificationPresenter(m_webEngine->page()->profile());

  if (m_lockWidget != nullptr) {
    m_lockWidget->setStyleSheet(
        "QWidget#login{background-color:palette(window)};"
        "QWidget#signup{background-color:palette(window)};");
    m_lockWidget->applyThemeQuirks();
  }
  update();
}

void MainWindow::toggleTheme() {
  if (m_settingsWidget != nullptr)
    m_settingsWidget->toggleTheme();
}

// ── Page theme ────────────────────────────────────────────────────────────────

// Every account that has a page, not just the one on screen. WhatsApp Web stores
// its theme per profile and each account is its own profile, so a page that is
// never told renders in whatever that profile last saved — light, for one that
// has never been told at all. Only the active account was ever told, which was
// invisible while every account was built at startup and had its theme applied
// as it loaded. It stopped being invisible once a page could first appear while
// another account was on screen: an account torn into its own window, grid view,
// and a dormant account coming to life. Those pages came up light against a dark
// app, and stayed light — the theme is pushed on a change and on load, and
// neither happens again for a page already loaded.
void MainWindow::updatePageTheme() {
  for (const Account &account : m_accounts)
    applyPageTheme(pageOf(account));
}

void MainWindow::applyPageTheme(QWebEnginePage *page) {
  if (!page)
    return;

  const QString globalTheme = SettingsManager::instance()
                                  .settings()
                                  .value("windowTheme", "light")
                                  .toString();
  QString accId;
  for (const Account &account : m_accounts) {
    if (pageOf(account) == page) {
      accId = account.id;
      break;
    }
  }
  const bool dark =
      AccountIdentity::effectiveTheme(accId, globalTheme) == "dark";

  // Sequence reverse-engineered from WhatsApp Web's own theme-toggle logic:
  //
  // 1. WA module calls via global require():
  //      WAWebUserPrefsGeneral.setSystemThemeMode(false)  -- disable "follow OS"
  //      WAWebUserPrefsGeneral.setTheme(theme)            -- persist preference
  //      WAWebThemeContext.applyThemeToUI(theme)          -- repaint UI
  //      WAWebSystemTheme.theme = theme                   -- update system ref
  //
  // 2. React class component setState -- walk fiber ancestors of .app-wrapper-web
  //    upward via .return until we find the component whose state has both
  //    .theme and .systemThemeMode, then setState({theme, systemThemeMode:false}).
  //    Fall back to forceUpdate() on ancestors if that component is not found.
  //
  // 3. DOM attributes + localStorage -- persists across reloads, covers
  //    any CSS-only observers.
  const QString js = QString(R"js(
    (function(theme) {
      var isDark = theme === 'dark';

      // ── 1. WA module calls via global require() ───────────────────────────
      if (typeof require === 'function') {
        try {
          var up = require('WAWebUserPrefsGeneral');
          if (up) {
            if (typeof up.setSystemThemeMode === 'function') up.setSystemThemeMode(false);
            if (typeof up.setTheme          === 'function') up.setTheme(theme);
          }
        } catch (e) {}
        try {
          var tc = require('WAWebThemeContext');
          if (tc && typeof tc.applyThemeToUI === 'function') tc.applyThemeToUI(theme);
        } catch (e) {}
        try {
          var st = require('WAWebSystemTheme');
          if (st) st.theme = theme;
        } catch (e) {}
      }

      // ── 2. React class component setState (upward fiber walk) ─────────────
      try {
        var wrapper = document.querySelector('.app-wrapper-web');
        var rk = wrapper && Object.keys(wrapper).find(function(k) {
          return k.startsWith('__reactFiber') || k.startsWith('__reactInternalInstance');
        });
        if (rk) {
          var fiber = wrapper[rk];
          var found = false;
          while (fiber) {
            var sn = fiber.stateNode;
            if (sn && sn.state &&
                sn.state.theme !== undefined &&
                sn.state.systemThemeMode !== undefined &&
                typeof sn.setState === 'function') {
              sn.setState({theme: theme, systemThemeMode: false});
              found = true;
              break;
            }
            fiber = fiber.return;
          }
          if (!found) {
            fiber = wrapper[rk];
            var count = 0;
            while (fiber && count < 10) {
              if (fiber.stateNode && typeof fiber.stateNode.forceUpdate === 'function') {
                try { fiber.stateNode.forceUpdate(); } catch (e) {}
                count++;
              }
              fiber = fiber.return;
            }
          }
        }
      } catch (e) {}

      // ── 3. DOM attributes + localStorage ─────────────────────────────────
      var root = document.documentElement;
      root.setAttribute('data-theme',      theme);
      root.setAttribute('data-color-mode', theme);
      root.style.colorScheme = theme;
      document.body.classList.toggle('dark', isDark);

      localStorage.setItem('theme', theme);
      localStorage.removeItem('system-theme-mode');
      try {
        window.dispatchEvent(new StorageEvent('storage', {
          key: 'theme', newValue: theme,
          storageArea: localStorage, url: location.href
        }));
      } catch (e) {}
    })('%1');
  )js").arg(dark ? "dark" : "light");

  page->runJavaScript(js);
}

QString MainWindow::getPageTheme() const {
  static QString theme = "web"; // implies light
  if (m_webEngine && m_webEngine->page()) {
    // Read back from the same localStorage key WhatsApp writes to, so we
    // always get the authoritative value regardless of DOM structure changes.
    m_webEngine->page()->runJavaScript(
        "(function(){"
        "  var v = localStorage.getItem('theme');"
        "  if (v === null) return '';"              // WhatsApp has not stored one
        "  try { v = JSON.parse(v); } catch(e) {}"  // handle both 'dark' and '"dark"'
        "  if (v === 'dark' || v === 'light') return v;"
        "  return '';"                              // anything else: no opinion
        "})();",
        [=](const QVariant &result) {
          const QString value = result.toString();
          // Only persist a theme the page actually reported. This ran on the
          // way out, while the page is being torn down, and runJavaScript then
          // calls back with an empty result — which the old code folded into
          // "light" and saved as if the user had chosen it. Every clean exit
          // therefore reset the theme, and the loss only showed up on the next
          // launch, which is why it looked like a startup bug.
          if (value != QLatin1String("dark") && value != QLatin1String("light"))
            return;
          theme = value;
          SettingsManager::instance().settings().setValue("windowTheme", theme);
        });
  }
  return theme;
}
