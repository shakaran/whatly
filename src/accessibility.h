#ifndef ACCESSIBILITY_H
#define ACCESSIBILITY_H

class QApplication;
class QWidget;

// Names for screen readers. A control says its own text; one that has none, such
// as a text field or a button with only an icon, takes the label it is next to,
// else its placeholder or its tooltip.
namespace Accessibility {

// Name the controls of `top` that have none. Names already given are kept.
void nameControls(QWidget *top);
// Do that for every window of the application as it is shown.
void install(QApplication *app);
// Make Tab go through `top` in the order its layouts show it, instead of the
// order in which the controls were created.
void orderByLayout(QWidget *top);
// Whether a screen reader would announce `control` as something.
bool hasName(QWidget *control);

} // namespace Accessibility

#endif // ACCESSIBILITY_H
