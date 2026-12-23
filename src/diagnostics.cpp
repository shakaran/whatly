#include "diagnostics.h"
#include "settingsmanager.h"
#include "typingprobe.h"

#include <QFile>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>

namespace Diagnostics {
namespace {
const char kEnabledKey[] = "diagnostics/scrollProbe";
const char kScriptName[] = "whatly-diagnostics-scroll-probe";
} // namespace

bool scrollProbeEnabled() {
  return SettingsManager::instance()
      .settings()
      .value(QLatin1String(kEnabledKey), false)
      .toBool();
}

void setScrollProbeEnabled(bool on) {
  SettingsManager::instance().settings().setValue(QLatin1String(kEnabledKey),
                                                  on);
}

QString scrollProbeScript() {
  QFile f(QStringLiteral(":/scripts/scroll-smoothness-probe.js"));
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    return QString();
  return QString::fromUtf8(f.readAll());
}

QString readbackScript() {
  return QStringLiteral(R"JS(
(function () {
  var scroll = null, typing = %1;
  try { scroll = JSON.parse(localStorage.getItem('__whatly_scroll_probe')); }
  catch (e) {}
  if (scroll && !(scroll.bursts || []).length) scroll = null;
  if (!scroll && !typing) return '';
  return JSON.stringify({ scroll: scroll, typing: typing ? JSON.parse(typing) : null });
})();
)JS").arg(TypingProbe::readbackScript().trimmed().chopped(1));
}

void install(QWebEngineProfile *profile) {
  if (!profile)
    return;
  auto *scripts = profile->scripts();
  const auto existing = scripts->find(QLatin1String(kScriptName));
  for (const auto &script : existing)
    scripts->remove(script);

  if (!scrollProbeEnabled())
    return;
  const QString src = scrollProbeScript() + QLatin1Char('\n') + TypingProbe::script();
  if (src.isEmpty())
    return;

  QWebEngineScript script;
  script.setName(QLatin1String(kScriptName));
  script.setSourceCode(src);
  script.setInjectionPoint(QWebEngineScript::DocumentReady);
  script.setWorldId(QWebEngineScript::MainWorld);
  script.setRunsOnSubFrames(false);
  scripts->insert(script);
}

} // namespace Diagnostics
