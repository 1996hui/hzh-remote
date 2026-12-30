#pragma once

#include <QImage>
#include <QWidget>

class QMouseEvent;
class QWheelEvent;
class QKeyEvent;
class QPaintEvent;

// Displays the remote desktop frame and captures local mouse/keyboard to send to the host.
class RemoteView : public QWidget {
    Q_OBJECT
public:
    explicit RemoteView(QWidget* parent = nullptr);

    void setFrame(const QImage& image);
    QSize frameSize() const { return frame_.size(); }

signals:
    void pointerMoved(double nx, double ny);
    void buttonClicked(int button, bool down);
    void wheelScrolled(int delta);
    void keyToggled(int vk, bool down);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;

private:
    QPointF toNormalized(const QPoint& pos) const;
    QRect targetRect() const;

    QImage frame_;
};
