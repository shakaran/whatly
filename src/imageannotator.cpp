#include "imageannotator.h"

#include <QDialogButtonBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QtMath>

namespace ImageAnnotator {

QImage pixelateRegion(const QImage &src, const QRect &rect, int blockSize) {
  if (src.isNull() || blockSize < 2)
    return src;
  const QRect area = rect.normalized().intersected(src.rect());
  if (area.isEmpty())
    return src;

  QImage out = src.convertToFormat(QImage::Format_ARGB32);
  QPainter p(&out);
  p.setPen(Qt::NoPen);
  for (int y = area.top(); y <= area.bottom(); y += blockSize) {
    for (int x = area.left(); x <= area.right(); x += blockSize) {
      const QRect block(x, y, qMin(blockSize, area.right() - x + 1),
                        qMin(blockSize, area.bottom() - y + 1));
      const QColor sample = out.pixelColor(block.center());
      p.fillRect(block, sample);
    }
  }
  return out;
}

QImage cropImage(const QImage &src, const QRect &rect) {
  if (src.isNull())
    return src;
  const QRect area = rect.normalized().intersected(src.rect());
  if (area.width() < 4 || area.height() < 4)
    return src;
  return src.copy(area);
}

void drawRectangle(QImage &img, const QRect &rect, const QColor &color,
                   int width) {
  if (img.isNull())
    return;
  const QRect area = rect.normalized().intersected(img.rect());
  if (area.width() < 2 || area.height() < 2)
    return;
  QPainter p(&img);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(color, width));
  p.setBrush(Qt::NoBrush);
  p.drawRect(area);
}

void drawArrow(QImage &img, const QPoint &from, const QPoint &to,
               const QColor &color, int width) {
  if (img.isNull() || from == to)
    return;
  QPainter p(&img);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  p.drawLine(from, to);

  const double angle = std::atan2(to.y() - from.y(), to.x() - from.x());
  const double headLen = 14.0 + width * 1.5;
  const double spread = M_PI / 6.0;
  const QPointF p1(to.x() - headLen * std::cos(angle - spread),
                   to.y() - headLen * std::sin(angle - spread));
  const QPointF p2(to.x() - headLen * std::cos(angle + spread),
                   to.y() - headLen * std::sin(angle + spread));
  p.setBrush(color);
  QPolygonF head;
  head << QPointF(to) << p1 << p2;
  p.drawPolygon(head);
}

} // namespace ImageAnnotator

ImageAnnotatorDialog::ImageAnnotatorDialog(const QImage &image,
                                           QWidget *parent)
    : QDialog(parent), m_original(image.convertToFormat(QImage::Format_ARGB32)),
      m_current(m_original) {
  setWindowTitle(tr("Annotate image"));
  resize(760, 560);

  auto *root = new QVBoxLayout(this);
  auto *toolbar = new QHBoxLayout;

  m_blurBtn = new QPushButton(tr("Blur"), this);
  m_rectBtn = new QPushButton(tr("Rectangle"), this);
  m_arrowBtn = new QPushButton(tr("Arrow"), this);
  m_cropBtn = new QPushButton(tr("Crop"), this);
  for (QPushButton *b : {m_blurBtn, m_rectBtn, m_arrowBtn, m_cropBtn}) {
    b->setCheckable(true);
    toolbar->addWidget(b);
  }
  toolbar->addStretch(1);

  m_undoBtn = new QPushButton(tr("Undo"), this);
  m_undoBtn->setEnabled(false);
  auto *resetBtn = new QPushButton(tr("Reset"), this);
  toolbar->addWidget(m_undoBtn);
  toolbar->addWidget(resetBtn);
  root->addLayout(toolbar);

  m_canvas = new QLabel(this);
  m_canvas->setAlignment(Qt::AlignCenter);
  m_canvas->setMouseTracking(false);
  m_canvas->installEventFilter(this);

  auto *scroll = new QScrollArea(this);
  scroll->setWidget(m_canvas);
  scroll->setWidgetResizable(true);
  root->addWidget(scroll, 1);

  auto *buttons = new QDialogButtonBox(
      QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  buttons->button(QDialogButtonBox::Ok)->setText(tr("Use image"));
  root->addWidget(buttons);

  connect(m_blurBtn, &QPushButton::clicked, this,
          [this]() { setTool(Tool::Blur); });
  connect(m_rectBtn, &QPushButton::clicked, this,
          [this]() { setTool(Tool::Rect); });
  connect(m_arrowBtn, &QPushButton::clicked, this,
          [this]() { setTool(Tool::Arrow); });
  connect(m_cropBtn, &QPushButton::clicked, this,
          [this]() { setTool(Tool::Crop); });
  connect(m_undoBtn, &QPushButton::clicked, this, [this]() {
    if (m_undoStack.isEmpty())
      return;
    m_current = m_undoStack.takeLast();
    m_undoBtn->setEnabled(!m_undoStack.isEmpty());
    refreshPreview();
  });
  connect(resetBtn, &QPushButton::clicked, this, [this]() {
    if (m_current == m_original)
      return;
    m_undoStack.append(m_current);
    m_current = m_original;
    m_undoBtn->setEnabled(true);
    refreshPreview();
  });
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

  setTool(Tool::Blur);
  refreshPreview();
}

void ImageAnnotatorDialog::setTool(Tool tool) {
  m_tool = tool;
  m_blurBtn->setChecked(tool == Tool::Blur);
  m_rectBtn->setChecked(tool == Tool::Rect);
  m_arrowBtn->setChecked(tool == Tool::Arrow);
  m_cropBtn->setChecked(tool == Tool::Crop);
}

void ImageAnnotatorDialog::refreshPreview() {
  if (!m_canvas || m_current.isNull())
    return;
  m_canvas->setPixmap(QPixmap::fromImage(m_current));
  m_canvas->resize(m_current.size());
}

QPoint ImageAnnotatorDialog::mapToImage(const QPoint &widgetPos) const {
  if (!m_canvas || m_current.isNull())
    return QPoint();
  const QSize imgSize = m_current.size();
  const QPoint offset((m_canvas->width() - imgSize.width()) / 2,
                      (m_canvas->height() - imgSize.height()) / 2);
  const QPoint p = widgetPos - offset;
  return QPoint(qBound(0, p.x(), imgSize.width() - 1),
                qBound(0, p.y(), imgSize.height() - 1));
}

void ImageAnnotatorDialog::applyStroke(const QPoint &from, const QPoint &to,
                                       bool commit) {
  QImage next = m_current;
  const QRect rect(from, to);
  switch (m_tool) {
  case Tool::Blur:
    next = ImageAnnotator::pixelateRegion(next, rect);
    break;
  case Tool::Rect:
    ImageAnnotator::drawRectangle(next, rect);
    break;
  case Tool::Arrow:
    ImageAnnotator::drawArrow(next, from, to);
    break;
  case Tool::Crop:
    if (commit) {
      next = ImageAnnotator::cropImage(next, rect);
    } else {
      ImageAnnotator::drawRectangle(next, rect, QColor(37, 211, 102), 2);
    }
    break;
  }
  if (commit) {
    if (next != m_current) {
      m_undoStack.append(m_current);
      m_current = next;
      m_undoBtn->setEnabled(true);
    }
    refreshPreview();
  } else {
    m_canvas->setPixmap(QPixmap::fromImage(next));
  }
}

bool ImageAnnotatorDialog::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_canvas) {
    if (event->type() == QEvent::MouseButtonPress) {
      auto *me = static_cast<QMouseEvent *>(event);
      if (me->button() == Qt::LeftButton) {
        m_dragging = true;
        m_dragStart = mapToImage(me->pos());
        m_dragEnd = m_dragStart;
        return true;
      }
    } else if (event->type() == QEvent::MouseMove && m_dragging) {
      auto *me = static_cast<QMouseEvent *>(event);
      m_dragEnd = mapToImage(me->pos());
      applyStroke(m_dragStart, m_dragEnd, false);
      return true;
    } else if (event->type() == QEvent::MouseButtonRelease && m_dragging) {
      auto *me = static_cast<QMouseEvent *>(event);
      m_dragging = false;
      m_dragEnd = mapToImage(me->pos());
      applyStroke(m_dragStart, m_dragEnd, true);
      return true;
    }
  }
  return QDialog::eventFilter(watched, event);
}
