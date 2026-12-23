#include "quickreply.h"
#include "waselectors.h"

namespace QuickReply {

QString focusComposerScript() {
  // Try the footer composer first (the reply box), then any editable box that
  // is not the search field. Retried briefly because the chat may still be
  // opening when the notification is clicked.
  return WaSelectors::withPage(QString::fromLatin1(R"JS(
(function () {
  'use strict';
  try {
    var wa = __WA__, tries = 0;
    var timer = setInterval(function () {
      if (++tries > 20) { clearInterval(timer); return; }
      var box = wa.composer();
      if (!box) return;
      clearInterval(timer);
      box.focus();
      // Put the caret at the end of any existing draft.
      var sel = window.getSelection && window.getSelection();
      if (sel && document.createRange) {
        var r = document.createRange();
        r.selectNodeContents(box);
        r.collapse(false);
        sel.removeAllRanges();
        sel.addRange(r);
      }
    }, 150);
  } catch (e) { /* never break the page */ }
})();
)JS"));
}

} // namespace QuickReply
