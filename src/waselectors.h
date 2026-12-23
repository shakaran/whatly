#ifndef WASELECTORS_H
#define WASELECTORS_H

#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QStringList>

// Where things are on WhatsApp Web's page: the one place to fix when WhatsApp
// moves them. Scripts that need the chat name, the message box, the Send button
// or the search box take them from here instead of carrying their own copy.
namespace WaSelectors {

// `script` with every __WA__ replaced by a JS object offering:
//   vis(e)               whether the element takes up space
//   composer()           the open chat's message box
//   lastBox(any)         the last visible editable box (any: visible or not);
//                        with a media preview open, that is its caption box
//   sendButton()         the Send button, or null
//   previewSendButton()  the media preview's Send; null while none is open
//   searchBox()          the chat list's search field
//   chatName()           the open chat's name, or ""
//   press(button)        a full pointer sequence; Send ignores a bare click()
QString withPage(const QString &script);

// Looks for the elements above and returns, as JSON,
// {"list":bool,"busy":bool,"missing":[...]}. Only fixed names of page parts:
// never a chat name or any text from the page.
QString checkScript();

// Turns repeated check results into findings. An element counts as missing only
// after three checks in a row, since the page is often between two states.
class PageCheck {
public:
  // Feed one result; returns what has just been confirmed missing.
  QStringList update(const QJsonObject &result);
  // One line for a bug report.
  QString summary() const;

private:
  QHash<QString, int> m_streak;
  QSet<QString> m_confirmed;
  bool m_sawList = false;
  bool m_checked = false;
};

// The summary of the last check, kept here for the bug report.
void setLastSummary(const QString &summary);
QString lastSummary();

} // namespace WaSelectors

#endif // WASELECTORS_H
