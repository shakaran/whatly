#ifndef CANNEDRESPONSES_H
#define CANNEDRESPONSES_H

#include <QDateTime>
#include <QList>
#include <QString>

// Saved replies ("canned responses"): short texts you send often. They are
// stored per account and surface in the command palette as "Insert: <title>",
// which types the text into WhatsApp Web's message box — so a stock reply is
// Ctrl+K, a few letters, Enter.
namespace CannedResponses {

struct Response {
  QString title; // shown in the palette
  QString text;  // inserted into the composer
};

QList<Response> all();
void setAll(const QList<Response> &responses);
void add(const QString &title, const QString &text);
void removeAt(int index);

// Expand dynamic placeholders ({date}, {time}, {datetime}, {clipboard},
// {contact}) in a saved reply. If `contactName` is empty, {contact} is kept so
// insertScript() can fill it from the active chat header in the page.
QString expandVariables(const QString &text,
                        const QString &contactName = QString(),
                        const QString &clipboardText = QString(),
                        const QDateTime &now = QDateTime::currentDateTime());

// JavaScript that inserts `text` at the caret in the message box. Pure, and
// escaped so any quotes/newlines in the text are safe.
QString insertScript(const QString &text);

} // namespace CannedResponses

#endif // CANNEDRESPONSES_H
