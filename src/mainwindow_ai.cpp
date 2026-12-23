// Translation and the AI assistant.
#include "mainwindow.h"

#include "aiassistant.h"
#include "chatexport.h"
#include "chatnav.h"
#include "common.h"
#include "settingsmanager.h"
#include "translator.h"

#include <QDialog>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <memory>

// ── Inline translation (idea #6) ────────────────────────────────────────────

// The target language: the configured code, or the base of the app UI language.
QString MainWindow::appTargetLanguage() const {
  const QString appLang = SettingsManager::instance()
                              .settings()
                              .value(QStringLiteral("language"))
                              .toString();
  return Translate::effectiveTargetLang(
      Translate::targetLang(),
      appLang.isEmpty() ? QLocale::system().name() : appLang);
}

void MainWindow::translateSelection() {
  if (!m_webEngine || !m_webEngine->page())
    return;
  m_webEngine->page()->runJavaScript(
      Translate::readSelectionScript(), [this](const QVariant &v) {
        runTranslation(v.toString(), /*intoComposer=*/false);
      });
}

void MainWindow::translateComposer() {
  if (!m_webEngine || !m_webEngine->page())
    return;
  m_webEngine->page()->runJavaScript(
      Translate::readComposerScript(), [this](const QVariant &v) {
        runTranslation(v.toString(), /*intoComposer=*/true);
      });
}

void MainWindow::runTranslation(const QString &text, bool intoComposer) {
  const QString trimmed = text.trimmed();
  auto toast = [this](const QString &msg) {
    if (m_webEngine && m_webEngine->page())
      m_webEngine->page()->runJavaScript(Translate::toastScript(msg));
  };
  if (!Translate::isEnabled()) {
    toast(tr("Inline translation is off (enable it in Settings → Translation)."));
    return;
  }
  if (trimmed.isEmpty()) {
    toast(intoComposer ? tr("The message box is empty.")
                       : tr("Select some text to translate first."));
    return;
  }
  if (!m_translator)
    m_translator = new Translator(this);

  // One request at a time: connect fresh handlers and tear both down when
  // either fires, so results never cross wires between calls.
  auto conns = std::make_shared<QList<QMetaObject::Connection>>();
  auto cleanup = [conns]() {
    for (const auto &c : *conns)
      QObject::disconnect(c);
    conns->clear();
  };
  conns->append(connect(
      m_translator, &Translator::translated, this,
      [this, intoComposer, toast, cleanup](const QString &out, const QString &) {
        cleanup();
        if (intoComposer) {
          if (m_webEngine && m_webEngine->page())
            m_webEngine->page()->runJavaScript(
                Translate::replaceComposerScript(out));
        } else {
          toast(out);
        }
      }));
  conns->append(connect(m_translator, &Translator::failed, this,
                        [toast, cleanup](const QString &err) {
                          cleanup();
                          toast(err);
                        }));
  m_translator->translate(trimmed, appTargetLanguage());
}

// ── AI assistant (idea #5) ──────────────────────────────────────────────────

void MainWindow::runAssistant(const QString &systemPrompt,
                              const QString &userPrompt,
                              std::function<void(const QString &)> onResult) {
  auto toast = [this](const QString &msg, bool persistent) {
    if (m_webEngine && m_webEngine->page())
      m_webEngine->page()->runJavaScript(
          Translate::toastScript(msg, persistent));
  };
  auto hideToast = [this]() {
    if (m_webEngine && m_webEngine->page())
      m_webEngine->page()->runJavaScript(Translate::hideToastScript());
  };
  if (!Ai::isEnabled()) {
    toast(tr("The AI assistant is off (enable it in Settings → AI assistant)."),
          false);
    return;
  }
  if (userPrompt.trimmed().isEmpty()) {
    toast(tr("There is nothing for the assistant to work on."), false);
    return;
  }
  if (!m_aiClient)
    m_aiClient = new AiClient(this);

  // A persistent toast while the model works (it can take a while, especially a
  // local one), removed as soon as the result or an error arrives. When free
  // memory is low, warn: a local model loading several GB can exhaust RAM and
  // destabilise the page (as opposed to a remote endpoint, which does not).
  const long freeMb = Ai::availableMemoryMb();
  if (freeMb >= 0 && freeMb < 1500)
    toast(tr("Asking the assistant… (low memory: %1 MB free; a local model "
             "may fail or slow the app)")
              .arg(freeMb),
          true);
  else
    toast(tr("Asking the assistant…"), true);

  auto conns = std::make_shared<QList<QMetaObject::Connection>>();
  auto cleanup = [conns]() {
    for (const auto &c : *conns)
      QObject::disconnect(c);
    conns->clear();
  };
  conns->append(connect(m_aiClient, &AiClient::completed, this,
                        [onResult, cleanup, hideToast](const QString &text) {
                          cleanup();
                          hideToast();
                          onResult(text);
                        }));
  conns->append(connect(m_aiClient, &AiClient::failed, this,
                        [this, toast, cleanup](const QString &err) {
                          cleanup();
                          toast(err, false);
                          // Also a desktop notification: the in-page toast is
                          // easy to miss (or gone) if the window lost focus
                          // during a slow request.
                          showNotification(tr("AI assistant"), err);
                        }));
  m_aiClient->complete(systemPrompt, userPrompt);
}

void MainWindow::showTextDialog(const QString &title, const QString &text) {
  auto *dlg = new QDialog(this);
  dlg->setAttribute(Qt::WA_DeleteOnClose);
  dlg->setWindowTitle(title);
  dlg->resize(520, 380);
  auto *lay = new QVBoxLayout(dlg);
  auto *edit = new QPlainTextEdit(dlg);
  edit->setPlainText(text);
  edit->setReadOnly(true);
  lay->addWidget(edit);
  auto *close = new QPushButton(tr("Close"), dlg);
  connect(close, &QPushButton::clicked, dlg, &QDialog::accept);
  lay->addWidget(close);
  dlg->show();
  dlg->raise();
  dlg->activateWindow();
}

void MainWindow::deliverAiText(const QString &text) {
  if (!m_webEngine || !m_webEngine->page()) {
    showTextDialog(tr("AI result"), text);
    return;
  }

  // Deliver exactly once, and never depend on the page staying responsive: a
  // heavy local model can leave the render process briefly unresponsive, and a
  // page callback that never fires would otherwise swallow the result. A timer
  // guarantees the result is shown (in a dialog) if we cannot confirm within a
  // short window that it landed in the composer.
  auto done = std::make_shared<bool>(false);
  QTimer::singleShot(3000, this, [this, text, done]() {
    if (*done)
      return;
    *done = true;
    showTextDialog(tr("AI result"), text);
  });

  auto *page = m_webEngine->page();
  page->runJavaScript(
      Translate::readComposerScript(), [this, text, done](const QVariant &b) {
        if (*done || !m_webEngine || !m_webEngine->page())
          return;
        const QString before = b.toString().trimmed();
        m_webEngine->page()->runJavaScript(Translate::replaceComposerScript(text));
        m_webEngine->page()->runJavaScript(
            Translate::readComposerScript(),
            [this, text, before, done](const QVariant &a) {
              if (*done)
                return;
              *done = true;
              const QString after = a.toString().trimmed();
              if (!after.isEmpty() && after != before) {
                if (m_webEngine && m_webEngine->page())
                  m_webEngine->page()->runJavaScript(
                      Translate::toastScript(tr("Message updated."), false));
              } else {
                // Composer did not change (e.g. window unfocused) — show it.
                showTextDialog(tr("AI result"), text);
              }
            });
      });
}

void MainWindow::aiSummarizeChat() {
  if (!m_webEngine || !m_webEngine->page())
    return;
  m_webEngine->page()->runJavaScript(
      Ai::readContextScript(200), [this](const QVariant &v) {
        runAssistant(Ai::summarizeSystemPrompt(), v.toString(),
                     [this](const QString &summary) {
                       showTextDialog(tr("Chat summary"), summary);
                     });
      });
}

void MainWindow::aiImproveComposer() {
  aiRewrite(Ai::improveSystemPrompt());
}

void MainWindow::aiRewrite(const QString &systemPrompt) {
  if (!m_webEngine || !m_webEngine->page())
    return;
  m_webEngine->page()->runJavaScript(
      Translate::readComposerScript(), [this, systemPrompt](const QVariant &v) {
        runAssistant(systemPrompt, v.toString(),
                     [this](const QString &rewritten) {
                       deliverAiText(rewritten);
                     });
      });
}

void MainWindow::aiSuggestReply() {
  if (!m_webEngine || !m_webEngine->page())
    return;
  m_webEngine->page()->runJavaScript(
      Ai::readContextScript(60), [this](const QVariant &v) {
        runAssistant(Ai::suggestReplySystemPrompt(), v.toString(),
                     [this](const QString &suggestion) {
                       deliverAiText(suggestion);
                     });
      });
}

void MainWindow::aiSummarizeUnread() {
  if (!m_webEngine || !m_webEngine->page())
    return;
  // The unread rows carry name, count and a preview — enough for a digest
  // without opening any chat (which would mark it read and disturb the user).
  m_webEngine->page()->runJavaScript(
      ChatNav::unreadDigestScript(20), [this](const QVariant &v) {
        const QString input = Ai::buildUnreadDigestInput(v.toString());
        if (input.trimmed().isEmpty()) {
          if (m_webEngine && m_webEngine->page())
            m_webEngine->page()->runJavaScript(Translate::toastScript(
                tr("No unread chats to summarise."), false));
          return;
        }
        runAssistant(Ai::unreadDigestSystemPrompt(), input,
                     [this](const QString &digest) {
                       showTextDialog(tr("Unread digest"), digest);
                     });
      });
}
