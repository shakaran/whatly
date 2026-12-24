#include "performance.h"
#include "portable.h"
#include "safemode.h"
#include "common.h"

#include <QCoreApplication>
#include <QSettings>
#include <QStringList>
#include <QWebEngineProfile>

namespace {
// Defaults preserve Whatly's historical behaviour: on Linux the GPU and GPU
// compositing are off (the long-standing blank-window workaround); on Windows
// the GPU stays on but compositing is off.
#ifdef Q_OS_WIN
constexpr bool kDefaultDisableGpu = false;
#else
constexpr bool kDefaultDisableGpu = true;
#endif
constexpr bool kDefaultDisableGpuCompositing = true;

// Cap on how far start-up crash recovery escalates the rendering flags.
constexpr int kMaxRecoveryLevel = 2;

bool g_justRecovered = false;

bool b(const QString &key, bool def) {
  return Performance::settings().value(key, def).toBool();
}
void setB(const QString &key, bool v) {
  Performance::settings().setValue(key, v);
}
} // namespace

namespace Performance {

QSettings &settings() {
  // Machine-wide: always the default profile's file, whatever account is active.
  // The names are literals rather than QCoreApplication's because this store is
  // first read from setChromiumFlags(), before QApplication exists to carry
  // them. That also means setting an application name cannot redirect it — so
  // without the escape hatch below, running the test suite rewrites the
  // developer's own settings (see tests/CMakeLists.txt).
  static QSettings *s = Portable::openSettings(
      kOrgName, qEnvironmentVariableIsEmpty("WHATLY_SETTINGS_APP")
                    ? kAppName
                    : qEnvironmentVariable("WHATLY_SETTINGS_APP"));
  return *s;
}

bool disableGpu() { return b(QStringLiteral("perf/disableGpu"), kDefaultDisableGpu); }
bool disableGpuCompositing() {
  return b(QStringLiteral("perf/disableGpuCompositing"), kDefaultDisableGpuCompositing);
}
bool disableGpuVsync() { return b(QStringLiteral("perf/disableGpuVsync"), false); }
bool inProcessGpu() { return b(QStringLiteral("perf/inProcessGpu"), false); }
bool ignoreGpuBlocklist() { return b(QStringLiteral("perf/ignoreGpuBlocklist"), false); }
bool singleProcess() { return b(QStringLiteral("perf/singleProcess"), false); }
bool processPerSite() { return b(QStringLiteral("perf/processPerSite"), false); }
bool webrtcShield() { return b(QStringLiteral("perf/webrtcShield"), false); }
bool webrtcPipeWire() {
#ifdef Q_OS_LINUX
  return b(QStringLiteral("perf/webrtcPipeWire"), true);
#else
  return b(QStringLiteral("perf/webrtcPipeWire"), false);
#endif
}

int jsMemoryLimitMb() {
  return settings().value(QStringLiteral("perf/jsMemoryLimitMb"), 0).toInt();
}
bool optimizeForSize() {
  return b(QStringLiteral("perf/optimizeForSize"), true);
}
QString cacheType() {
  return settings().value(QStringLiteral("perf/cacheType"), QStringLiteral("disk")).toString();
}
bool suspendInactiveAccounts() {
  return b(QStringLiteral("perf/suspendInactiveAccounts"), false);
}
int suspendAfterMinutes() {
  const int m = settings().value(QStringLiteral("perf/suspendAfterMinutes"), 15).toInt();
  return m < 1 ? 1 : m;
}
bool shouldSuspendAccount(bool enabled, bool isActive, bool isVisible,
                          int idleSecs, int thresholdSecs) {
  // Only a background (non-active, off-screen) account that has been idle past
  // the threshold is suspended. The active or any visible view is never frozen,
  // so a single-account user (whose only account is always active) is never
  // affected.
  return enabled && !isActive && !isVisible && idleSecs >= thresholdSecs;
}
bool unloadOffscreenWindows() {
  return b(QStringLiteral("perf/unloadOffscreenWindows"), false);
}
bool shouldUnloadWithWindow(bool enabled, bool alsoOffscreen,
                            bool windowOffscreen, int awaySecs,
                            int thresholdSecs) {
  // Both switches are required — this is an extension of the option above, not a
  // rule of its own — and so is the same waiting time, which is why the delay is
  // not repeated next to the box. Which tab the account is on has no say: the
  // whole window is off screen, so none of its accounts is being read.
  return enabled && alsoOffscreen && windowOffscreen &&
         awaySecs >= thresholdSecs;
}

QString fontHinting() {
  // "" means leave Chromium's default (derived from fontconfig); otherwise one
  // of none/slight/medium/full. See --font-render-hinting (issue #37).
  return settings().value(QStringLiteral("perf/fontHinting"), QString()).toString();
}
int cacheMaxMb() { return settings().value(QStringLiteral("perf/cacheMaxMb"), 0).toInt(); }
double interfaceScaleFactor() {
  return settings().value(QStringLiteral("perf/interfaceScaleFactor"), 0.0).toDouble();
}

void setDisableGpu(bool v) { setB(QStringLiteral("perf/disableGpu"), v); }
void setDisableGpuCompositing(bool v) { setB(QStringLiteral("perf/disableGpuCompositing"), v); }
void setDisableGpuVsync(bool v) { setB(QStringLiteral("perf/disableGpuVsync"), v); }
void setInProcessGpu(bool v) { setB(QStringLiteral("perf/inProcessGpu"), v); }
void setIgnoreGpuBlocklist(bool v) { setB(QStringLiteral("perf/ignoreGpuBlocklist"), v); }
void setSingleProcess(bool v) { setB(QStringLiteral("perf/singleProcess"), v); }
void setProcessPerSite(bool v) { setB(QStringLiteral("perf/processPerSite"), v); }
void setWebrtcShield(bool v) { setB(QStringLiteral("perf/webrtcShield"), v); }
void setWebrtcPipeWire(bool v) { setB(QStringLiteral("perf/webrtcPipeWire"), v); }
void setJsMemoryLimitMb(int mb) {
  settings().setValue(QStringLiteral("perf/jsMemoryLimitMb"), qMax(0, mb));
}
void setOptimizeForSize(bool v) {
  setB(QStringLiteral("perf/optimizeForSize"), v);
}
void setCacheType(const QString &type) {
  settings().setValue(QStringLiteral("perf/cacheType"), type);
}
void setFontHinting(const QString &level) {
  settings().setValue(QStringLiteral("perf/fontHinting"), level);
}
void setSuspendInactiveAccounts(bool v) {
  setB(QStringLiteral("perf/suspendInactiveAccounts"), v);
}
void setSuspendAfterMinutes(int m) {
  settings().setValue(QStringLiteral("perf/suspendAfterMinutes"), qMax(1, m));
}
void setUnloadOffscreenWindows(bool v) {
  setB(QStringLiteral("perf/unloadOffscreenWindows"), v);
}
void setCacheMaxMb(int mb) {
  settings().setValue(QStringLiteral("perf/cacheMaxMb"), qMax(0, mb));
}
void setInterfaceScaleFactor(double factor) {
  settings().setValue(QStringLiteral("perf/interfaceScaleFactor"),
                      factor < 0.0 ? 0.0 : factor);
}

void evaluateStartup() {
  g_justRecovered = false;
  if (SafeMode::isOn())
    return; // already the safest start; leave the record for the next one
  QSettings &s = settings();
  if (!s.value(QStringLiteral("perf/startupPending"), false).toBool()) {
    // A new version may have fixed it: give the normal way another chance.
    if (const QVariant kept = s.value(QStringLiteral("perf/recoveryKeptBy"));
        kept.isValid() &&
        kept.toString() != QCoreApplication::applicationVersion()) {
      s.setValue(QStringLiteral("perf/recoveryLevel"), 0);
      s.remove(QStringLiteral("perf/recoveryKeptBy"));
      s.remove(QStringLiteral("perf/recoveredStarts"));
      s.sync();
    }
    return;
  }
  g_justRecovered = true;
  // The previous GUI launch armed the watch but never cleared it → it crashed
  // before the page loaded. Bump the recovery level (capped) and consume the
  // pending flag so this crash is counted exactly once.
  const int level = qMin(
      kMaxRecoveryLevel,
      s.value(QStringLiteral("perf/recoveryLevel"), 0).toInt() + 1);
  s.setValue(QStringLiteral("perf/recoveryLevel"), level);
  s.setValue(QStringLiteral("perf/startupPending"), false);
  s.sync();
}

int recoveryLevel() {
  if (SafeMode::isOn())
    return 0;
  return qBound(
      0, settings().value(QStringLiteral("perf/recoveryLevel"), 0).toInt(),
      kMaxRecoveryLevel);
}

bool justRecovered() { return g_justRecovered; }

void disarmStartupWatch() {
  if (SafeMode::isOn())
    return;
  settings().setValue(QStringLiteral("perf/startupPending"), false);
  settings().sync();
}

void armStartupWatch() {
  if (SafeMode::isOn())
    return;
  settings().setValue(QStringLiteral("perf/startupPending"), true);
  settings().sync();
}

void markStartupSucceeded() {
  if (SafeMode::isOn())
    return;
  QSettings &s = settings();
  // Every page that loads calls this; only the first one ends a start.
  if (!s.value(QStringLiteral("perf/startupPending"), false).toBool())
    return;
  s.setValue(QStringLiteral("perf/startupPending"), false);
  const QString starts = QStringLiteral("perf/recoveredStarts");
  if (recoveryLevel() == 0) {
    s.remove(starts);
  } else if (!s.contains(QStringLiteral("perf/recoveryKeptBy"))) {
    const int rescued = s.value(starts, 0).toInt() + 1;
    s.setValue(starts, rescued);
    if (rescued < 2)
      s.setValue(QStringLiteral("perf/recoveryLevel"), 0);
    else
      s.setValue(QStringLiteral("perf/recoveryKeptBy"),
                 QCoreApplication::applicationVersion());
  }
  s.sync();
}

QString chromiumFlagFragment() {
  if (SafeMode::isOn())
    return QStringLiteral("--disable-gpu --disable-gpu-compositing");
  QStringList f;
  if (disableGpu())
    f << QStringLiteral("--disable-gpu");
  if (disableGpuCompositing())
    f << QStringLiteral("--disable-gpu-compositing");
  if (disableGpuVsync())
    f << QStringLiteral("--disable-gpu-vsync");
  if (inProcessGpu())
    f << QStringLiteral("--in-process-gpu");
  if (ignoreGpuBlocklist())
    f << QStringLiteral("--ignore-gpu-blocklist");
  if (singleProcess())
    f << QStringLiteral("--single-process");
  if (processPerSite())
    f << QStringLiteral("--process-per-site");
  if (webrtcShield())
    f << QStringLiteral(
        "--force-webrtc-ip-handling-policy=disable_non_proxied_udp");
  if (webrtcPipeWire())
    f << QStringLiteral("--enable-features=WebRTCPipeWireCapturer");
  // V8 heap tuning, packed into a single --js-flags token. Qt tokenises
  // QTWEBENGINE_CHROMIUM_FLAGS on whitespace, so the value passed to Chromium
  // must not itself contain a space — only one sub-flag can travel here. An
  // explicit heap cap is the stronger, user-chosen bound, so it wins the slot
  // when set; otherwise optimize-for-size trims the baseline heap by default.
  if (const int mb = jsMemoryLimitMb(); mb > 0)
    f << QStringLiteral("--js-flags=--max-old-space-size=%1").arg(mb);
  else if (optimizeForSize())
    f << QStringLiteral("--js-flags=--optimize-for-size");

  // Font hinting. WhatsApp Web glyphs can render with heavier hinting than a
  // stock browser because Qt WebEngine follows the system fontconfig; letting
  // the user force a level fixes that mismatch (issue #37). Empty = leave the
  // default. The value is one word, so it is safe as a single flag token.
  if (const QString hint = fontHinting();
      hint == QLatin1String("none") || hint == QLatin1String("slight") ||
      hint == QLatin1String("medium") || hint == QLatin1String("full"))
    f << QStringLiteral("--font-render-hinting=%1").arg(hint);

  // Start-up crash recovery (issue #3): after a crash before the page loaded,
  // force progressively safer rendering. Level 1 drops all GPU/GL use for the
  // pure-software compositor (which renders WhatsApp Web's 2D content fine);
  // level 2 also folds the GPU work into the browser process. Deduplicated
  // against whatever the user's own GPU settings already added.
  if (const int level = recoveryLevel(); level > 0) {
    QStringList safe{QStringLiteral("--disable-gpu"),
                     QStringLiteral("--disable-gpu-compositing"),
                     QStringLiteral("--disable-software-rasterizer")};
    if (level >= 2)
      safe << QStringLiteral("--in-process-gpu")
           << QStringLiteral("--disable-gpu-sandbox");
    for (const QString &flag : std::as_const(safe))
      if (!f.contains(flag))
        f << flag;
  }
  return f.join(QLatin1Char(' '));
}

void applyToProfile(QWebEngineProfile *profile) {
  if (!profile)
    return;
  const QString type = cacheType();
  if (type == QLatin1String("memory"))
    profile->setHttpCacheType(QWebEngineProfile::MemoryHttpCache);
  else if (type == QLatin1String("none"))
    profile->setHttpCacheType(QWebEngineProfile::NoCache);
  else
    profile->setHttpCacheType(QWebEngineProfile::DiskHttpCache);

  if (const int mb = cacheMaxMb(); mb > 0)
    profile->setHttpCacheMaximumSize(static_cast<int>(mb) * 1024 * 1024);
}

} // namespace Performance
