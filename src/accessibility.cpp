#include "accessibility.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QTextDocumentFragment>
#include <QTextEdit>

#include <algorithm>
#include <utility>

namespace {

QString plain(QString text) {
  if (Qt::mightBeRichText(text))
    text = QTextDocumentFragment::fromHtml(text).toPlainText();
  // "&File" is File with a shortcut, "&&" a real ampersand.
  static const QChar mark(0x1);
  text.replace(QLatin1String("&&"), mark).remove(QLatin1Char('&'));
  text = text.replace(mark, QLatin1Char('&')).simplified();
  while (text.endsWith(QLatin1Char(':')))
    text.chop(1);
  return text;
}

QLabel *buddyOf(const QWidget *w) {
  const QList<QLabel *> labels = w->window()->findChildren<QLabel *>();
  for (QLabel *l : labels)
    if (l->buddy() == w)
      return l;
  return nullptr;
}

bool contains(const QLayoutItem *item, const QWidget *w) {
  if (item->widget())
    return item->widget() == w || item->widget()->isAncestorOf(w);
  if (const QLayout *l = const_cast<QLayoutItem *>(item)->layout())
    for (int i = 0; i < l->count(); ++i)
      if (contains(l->itemAt(i), w))
        return true;
  return false;
}

// The text of a label or of a check box, which often says what follows it. A
// whole paragraph is an explanation, not a name.
QString labelText(const QWidget *w) {
  QString text;
  if (const auto *l = qobject_cast<const QLabel *>(w))
    text = plain(l->text());
  else if (const auto *c = qobject_cast<const QCheckBox *>(w))
    text = plain(c->text());
  return text.size() > 90 ? QString() : text;
}

// The label in front of `w` in `layout`, or in the layouts around it.
QString labelIn(const QLayout *layout, const QWidget *w) {
  for (int i = 0; i < layout->count(); ++i) {
    const QLayoutItem *item = layout->itemAt(i);
    if (!contains(item, w))
      continue;
    if (const QLayout *inner = const_cast<QLayoutItem *>(item)->layout()) {
      const QString found = labelIn(inner, w);
      if (!found.isEmpty())
        return found;
    }
    if (const auto *form = qobject_cast<const QFormLayout *>(layout)) {
      int row = -1;
      QFormLayout::ItemRole role;
      form->getItemPosition(i, &row, &role);
      const QLayoutItem *label =
          row < 0 ? nullptr : form->itemAt(row, QFormLayout::LabelRole);
      if (role == QFormLayout::FieldRole && label)
        return labelText(label->widget());
      return QString();
    }
    if (const auto *grid = qobject_cast<const QGridLayout *>(layout)) {
      int row, column, rows, columns;
      grid->getItemPosition(i, &row, &column, &rows, &columns);
      QString checkBox;
      for (int c = column - 1; c >= 0; --c) {
        const QLayoutItem *left = grid->itemAtPosition(row, c);
        const QWidget *previous =
            left ? const_cast<QLayoutItem *>(left)->widget() : nullptr;
        if (qobject_cast<const QLabel *>(previous))
          return labelText(previous);
        if (checkBox.isEmpty())
          checkBox = labelText(previous);
      }
      if (!checkBox.isEmpty())
        return checkBox;
    }
    for (int before = i - 1; before >= 0; --before) {
      const QWidget *previous = layout->itemAt(before)->widget();
      const QString text = labelText(previous);
      if (!text.isEmpty())
        return text;
      if (previous)
        break; // that label belongs to something else
    }
    return QString();
  }
  return QString();
}

QString nameFor(const QWidget *w) {
  if (const auto *b = qobject_cast<const QAbstractButton *>(w))
    return plain(b->toolTip());
  for (const QWidget *p = w->parentWidget(); p; p = p->parentWidget()) {
    if (p->layout()) {
      const QString label = labelIn(p->layout(), w);
      if (!label.isEmpty())
        return label;
    }
    // A box with a title and this in it, and nothing nearer.
    if (const auto *g = qobject_cast<const QGroupBox *>(p))
      if (!g->title().isEmpty())
        return plain(g->title());
    if (p->isWindow())
      break;
  }
  if (const auto *e = qobject_cast<const QLineEdit *>(w))
    if (!e->placeholderText().isEmpty())
      return plain(e->placeholderText());
  if (const auto *e = qobject_cast<const QPlainTextEdit *>(w))
    if (!e->placeholderText().isEmpty())
      return plain(e->placeholderText());
  if (const auto *e = qobject_cast<const QTextEdit *>(w))
    if (!e->placeholderText().isEmpty())
      return plain(e->placeholderText());
  if (!w->toolTip().isEmpty())
    return plain(w->toolTip());
  // The list or the text that a window is there to show.
  const bool content = qobject_cast<const QAbstractItemView *>(w) ||
                       qobject_cast<const QTextEdit *>(w) ||
                       qobject_cast<const QPlainTextEdit *>(w);
  return content ? w->window()->windowTitle() : QString();
}

// Kinds that show a value but do not say what it is.
bool needsName(const QWidget *w) {
  // The parts of another control, such as the line edit of a spin box.
  if (qobject_cast<const QAbstractSpinBox *>(w->parentWidget()) ||
      qobject_cast<const QComboBox *>(w->parentWidget()) ||
      qobject_cast<const QKeySequenceEdit *>(w->parentWidget()) ||
      w->inherits("QComboBoxListView") || qobject_cast<const QHeaderView *>(w))
    return false;
  if (const auto *b = qobject_cast<const QAbstractButton *>(w)) {
    // "+" and "⟳" are read out, but say nothing.
    for (const QChar c : b->text())
      if (c.isLetterOrNumber())
        return false;
    return b->focusPolicy() != Qt::NoFocus;
  }
  return qobject_cast<const QLineEdit *>(w) ||
         qobject_cast<const QAbstractSpinBox *>(w) ||
         qobject_cast<const QComboBox *>(w) ||
         qobject_cast<const QAbstractItemView *>(w) ||
         qobject_cast<const QTextEdit *>(w) ||
         qobject_cast<const QPlainTextEdit *>(w) ||
         qobject_cast<const QKeySequenceEdit *>(w) ||
         (qobject_cast<const QAbstractSlider *>(w) &&
          w->focusPolicy() != Qt::NoFocus);
}

void collect(QLayout *layout, QList<QWidget *> &out);

void collect(QWidget *w, QList<QWidget *> &out) {
  if (w->focusPolicy() & Qt::TabFocus)
    out << w;
  if (qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QComboBox *>(w) ||
      qobject_cast<QLineEdit *>(w))
    return; // what is inside is part of it
  if (auto *area = qobject_cast<QScrollArea *>(w)) {
    if (area->widget())
      collect(area->widget(), out);
  } else if (w->layout()) {
    collect(w->layout(), out);
  }
}

void collect(QLayout *layout, QList<QWidget *> &out) {
  struct Cell {
    int row, column;
    QLayoutItem *item;
  };
  QList<Cell> cells;
  for (int i = 0; i < layout->count(); ++i) {
    int row = i, column = 0, rows, columns;
    QFormLayout::ItemRole role;
    if (auto *grid = qobject_cast<QGridLayout *>(layout)) {
      grid->getItemPosition(i, &row, &column, &rows, &columns);
    } else if (auto *form = qobject_cast<QFormLayout *>(layout)) {
      form->getItemPosition(i, &row, &role);
      column = role;
    }
    cells << Cell{row, column, layout->itemAt(i)};
  }
  std::stable_sort(cells.begin(), cells.end(), [](const Cell &a, const Cell &b) {
    return a.row != b.row ? a.row < b.row : a.column < b.column;
  });
  for (const Cell &c : std::as_const(cells)) {
    if (c.item->widget())
      collect(c.item->widget(), out);
    else if (c.item->layout())
      collect(c.item->layout(), out);
  }
}

class Namer : public QObject {
public:
  using QObject::QObject;
  bool eventFilter(QObject *o, QEvent *e) override {
    if (e->type() == QEvent::Show && o->isWidgetType()) {
      auto *w = static_cast<QWidget *>(o);
      if (w->isWindow())
        Accessibility::nameControls(w);
    }
    return false;
  }
};

} // namespace

bool Accessibility::hasName(QWidget *control) {
  if (!needsName(control) || !control->accessibleName().trimmed().isEmpty())
    return true;
  const QLabel *label = buddyOf(control);
  return label && !label->text().trimmed().isEmpty();
}

void Accessibility::nameControls(QWidget *top) {
  const QList<QWidget *> all = top->findChildren<QWidget *>();
  for (QWidget *w : all)
    if (!hasName(w))
      w->setAccessibleName(nameFor(w));
}

void Accessibility::orderByLayout(QWidget *top) {
  if (!top->layout())
    return;
  QList<QWidget *> order;
  collect(top->layout(), order);
  for (int i = 1; i < order.size(); ++i)
    QWidget::setTabOrder(order[i - 1], order[i]);
  // The chain is a ring: a first control that was created last would stay last.
  if (order.size() > 2) {
    QWidget::setTabOrder(order[1], order[0]);
    QWidget::setTabOrder(order[0], order[1]);
    QWidget::setTabOrder(order[1], order[2]);
  }
}

void Accessibility::install(QApplication *app) {
  app->installEventFilter(new Namer(app));
}
