#ifndef TYPINGPROBE_H
#define TYPINGPROBE_H

#include <QString>

// Measures how long a key takes to show in the message box, for reports of
// delayed typing (#137). Part of the opt-in diagnostics.
//
// Only times are kept, and only in the page's memory: never which key it was,
// nor what was written, nor where.
namespace TypingProbe {

QString script();
QString stopScript();
// Returns what was measured as JSON, or "" when there is nothing yet.
QString readbackScript();

// One line for the bug report, from that JSON. Empty when it says nothing.
QString describe(const QString &json);

// Kept for Utils::appDebugInfoMarkdown(), which has no page to ask.
void remember(const QString &json);
QString remembered();

} // namespace TypingProbe

#endif // TYPINGPROBE_H
