#ifndef IMAGEANNOTATOR_H
#define IMAGEANNOTATOR_H

#include <QColor>
#include <QDialog>
#include <QImage>
#include <QList>
#include <QPoint>
#include <QRect>

class QLabel;
class QPushButton;

// Pure image-annotation operations (pixelate/blur, crop, rectangle, arrow)
// used by ImageAnnotatorDialog before sending a screenshot or image.
namespace ImageAnnotator {
QImage pixelateRegion(const QImage &src, const QRect &rect, int blockSize = 12);
QImage cropImage(const QImage &src, const QRect &rect);
void drawRectangle(QImage &img, const QRect &rect,
                   const QColor &color = QColor(220, 38, 38), int width = 3);
void drawArrow(QImage &img, const QPoint &from, const QPoint &to,
               const QColor &color = QColor(220, 38, 38), int width = 3);
} // namespace ImageAnnotator

// Lightweight screenshot/image editor dialog: lets the user pixelate sensitive
// regions, draw rectangles or arrows, and crop before pasting into a chat.
class ImageAnnotatorDialog : public QDialog {
  Q_OBJECT
public:
  enum class Tool { Blur, Rect, Arrow, Crop };

  explicit ImageAnnotatorDialog(const QImage &image,
                                QWidget *parent = nullptr);

  QImage resultImage() const { return m_current; }

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  void setTool(Tool tool);
  void refreshPreview();
  QPoint mapToImage(const QPoint &widgetPos) const;
  void applyStroke(const QPoint &from, const QPoint &to, bool commit);

  QImage m_original;
  QImage m_current;
  QList<QImage> m_undoStack;
  Tool m_tool = Tool::Blur;
  bool m_dragging = false;
  QPoint m_dragStart;
  QPoint m_dragEnd;

  QLabel *m_canvas = nullptr;
  QPushButton *m_blurBtn = nullptr;
  QPushButton *m_rectBtn = nullptr;
  QPushButton *m_arrowBtn = nullptr;
  QPushButton *m_cropBtn = nullptr;
  QPushButton *m_undoBtn = nullptr;
};

#endif // IMAGEANNOTATOR_H
