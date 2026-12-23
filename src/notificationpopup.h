#ifndef NOTIFICATIONPOPUP_H
#define NOTIFICATIONPOPUP_H

#include "settingsmanager.h"
#include "utils.h"
#include "widgets/scrolltext/scrolltext.h"

#include <QApplication>
#include <QDebug>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScreen>
#include <QSpacerItem>
#include <QTimer>
#include <QVBoxLayout>
#include <QWebEngineNotification>

#include <memory>

class NotificationPopup : public QWidget {
  Q_OBJECT

  QLabel m_icon, m_title;
  ScrollText m_message;
  QWidget *m_baseLineWidget = nullptr;
  QWidget *m_buttons = nullptr; // only shown for messages
  QHBoxLayout *m_buttonsLayout = nullptr;
  std::unique_ptr<QWebEngineNotification> notification;

public:
  NotificationPopup(QWidget *parent) : QWidget(parent) {
    setWindowFlags(Qt::ToolTip);

    auto baseLayout = new QVBoxLayout(this);
    baseLayout->setContentsMargins(0, 0, 0, 0);

    auto rootLayout = new QHBoxLayout;
    baseLayout->addLayout(rootLayout);

    m_icon.setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    rootLayout->addWidget(&m_icon);

    auto bodyLayout = new QVBoxLayout;
    rootLayout->addLayout(bodyLayout);

    auto titleLayout = new QHBoxLayout;
    titleLayout->setContentsMargins(0, 0, 9, 0);
    bodyLayout->addLayout(titleLayout);

    titleLayout->addWidget(&m_title);
    titleLayout->addItem(new QSpacerItem(0, 0, QSizePolicy::Expanding));

    auto close = new QPushButton(tr("Close"));
    connect(close, &QPushButton::clicked, this, &NotificationPopup::onClosed);
    titleLayout->addWidget(close);

    bodyLayout->addWidget(&m_message);

    m_buttons = new QWidget(this);
    m_buttonsLayout = new QHBoxLayout(m_buttons);
    m_buttonsLayout->setContentsMargins(0, 0, 9, 0);
    m_buttons->hide();
    bodyLayout->addWidget(m_buttons);

    m_baseLineWidget = new QWidget(this);
    m_baseLineWidget->setFixedHeight(6);
    m_baseLineWidget->setStyleSheet("background-color: rgb(6, 207, 156);");
    baseLayout->addWidget(m_baseLineWidget);

    this->adjustSize();
  }

  // (action, label) pairs, reported through buttonPressed.
  void setButtons(const QList<QPair<QString, QString>> &buttons) {
    qDeleteAll(m_buttons->findChildren<QPushButton *>());
    for (const auto &[action, label] : buttons) {
      auto *b = new QPushButton(label, m_buttons);
      b->setObjectName(action);
      connect(b, &QPushButton::clicked, this, [this, action = action]() {
        emit buttonPressed(action);
        onClosed();
      });
      m_buttonsLayout->addWidget(b);
    }
    m_buttons->setVisible(!buttons.isEmpty());
  }

  void setAccentColor(const QColor &color) {
    if (!m_baseLineWidget)
      return;
    const QString cssColor =
        color.isValid() ? color.name(QColor::HexRgb)
                        : QStringLiteral("rgb(6, 207, 156)");
    m_baseLineWidget->setStyleSheet(
        QStringLiteral("background-color: %1;").arg(cssColor));
  }

  void present(QScreen *screen, QString title, QString message,
               const QPixmap image) {
    m_title.setText("<b>" + title + "</b>");
    m_message.setText(message);
    m_icon.setPixmap(
        image.scaledToHeight(m_icon.height(), Qt::SmoothTransformation));
    this->adjustSize();

    QTimer::singleShot(SettingsManager::instance()
                           .settings()
                           .value("notificationTimeOut", 9000)
                           .toInt(),
                       this, [=]() { onClosed(); });

    animateIn(screen);
  }

  void present(QScreen *screen,
               std::unique_ptr<QWebEngineNotification> &newNotification) {
    if (notification) {
      notification->close();
      notification.reset();
    }

    notification.swap(newNotification);

    m_title.setText("<b>" + notification->title() + "</b>");
    m_message.setText(notification->message());
    m_icon.setPixmap(QPixmap::fromImage(notification->icon())
                         .scaledToHeight(m_icon.height()));

    notification->show();
    this->adjustSize();

    connect(notification.get(), &QWebEngineNotification::closed, this,
            &NotificationPopup::onClosed);
    QTimer::singleShot(SettingsManager::instance()
                           .settings()
                           .value("notificationTimeOut", 9000)
                           .toInt(),
                       notification.get(), [&]() { onClosed(); });

    animateIn(screen);
  }

protected slots:
  void animateIn(QScreen *screen) {
      if (!screen) {
          return;
      }

      QRect screenRect = screen->availableGeometry();
      // Finalise the size first — otherwise width()/height() are stale here and
      // the popup lands off the corner with its top and left edges clipped.
      this->adjustSize();
      const int margin = 20;  // keep at least a character clear of the screen edge
      const QPoint target = Utils::topRightWithin(screenRect, this->size(), margin);
      int x = target.x();
      int y = target.y();

      QPropertyAnimation *a = new QPropertyAnimation(this, "pos");
      a->setDuration(200);
      a->setStartValue(QPoint(x - 10, y));
      a->setEndValue(QPoint(x, y));
      a->setEasingCurve(QEasingCurve::InCubic);
      a->start(QPropertyAnimation::DeleteWhenStopped);

      this->show();
  }

  void onClosed() {
    auto pos = mapToGlobal(QPoint(0, 0));
    QPropertyAnimation *a = new QPropertyAnimation(this, "pos");
    a->setDuration(150);
    a->setStartValue(pos);
    a->setEndValue(QPoint(pos.x(), -(this->height() + 20)));
    a->setEasingCurve(QEasingCurve::Linear);

    connect(a, &QPropertyAnimation::finished, this, [=]() {
      if (notification) {
        notification->close();
        notification.reset();
      }
      this->close();
    });
    a->start(QPropertyAnimation::DeleteWhenStopped);
  }

protected:
  void mouseReleaseEvent(QMouseEvent *event) override {
    QWidget::mouseReleaseEvent(event);
    if (event->button() == Qt::LeftButton) {
      emit notification_clicked();
      if (notification)
        notification->click();
      onClosed();
    }
  }
signals:
  void notification_clicked();
  void buttonPressed(const QString &action);
};

#endif // NOTIFICATIONPOPUP_H
