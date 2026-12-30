#include "remoteview.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <cmath>

#if defined(Q_OS_WIN)
#include <windows.h>
#endif

RemoteView::RemoteView(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(320, 180);
    setCursor(Qt::CrossCursor);
}

void RemoteView::setFrame(const QImage& image) {
    if (frame_.size() != image.size()) {
        setMinimumSize(image.width() > 0 ? image.width() : 320, image.height() > 0 ? image.height() : 180);
    }
    frame_ = image;
    update();
}

QRect RemoteView::targetRect() const {
    if (frame_.isNull()) return rect();
    QSize scaled = frame_.size().scaled(size(), Qt::KeepAspectRatio);
    QRect target(QPoint(0, 0), scaled);
    target.moveCenter(rect().center());
    return target;
}

QPointF RemoteView::toNormalized(const QPoint& pos) const {
    const QRect target = targetRect();
    if (target.width() <= 0 || target.height() <= 0) return {0, 0};
    const double nx = (pos.x() - target.left()) / static_cast<double>(target.width());
    const double ny = (pos.y() - target.top()) / static_cast<double>(target.height());
    return {std::fmin(1.0, std::fmax(0.0, nx)), std::fmin(1.0, std::fmax(0.0, ny))};
}

void RemoteView::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor("#04070e"));
    if (frame_.isNull()) {
        painter.setPen(QColor("#8c9cb6"));
        painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("等待画面…"));
        return;
    }
    painter.drawImage(targetRect(), frame_);
}

void RemoteView::mouseMoveEvent(QMouseEvent* event) {
    const QPointF p = toNormalized(event->pos());
    emit pointerMoved(p.x(), p.y());
    QWidget::mouseMoveEvent(event);
}

void RemoteView::mousePressEvent(QMouseEvent* event) {
    setFocus();
    int button = 0;
    if (event->button() == Qt::RightButton) button = 1;
    else if (event->button() == Qt::MiddleButton) button = 2;
    const QPointF p = toNormalized(event->pos());
    emit pointerMoved(p.x(), p.y());
    emit buttonClicked(button, true);
    QWidget::mousePressEvent(event);
}

void RemoteView::mouseReleaseEvent(QMouseEvent* event) {
    int button = 0;
    if (event->button() == Qt::RightButton) button = 1;
    else if (event->button() == Qt::MiddleButton) button = 2;
    emit buttonClicked(button, false);
    QWidget::mouseReleaseEvent(event);
}

void RemoteView::wheelEvent(QWheelEvent* event) {
    emit wheelScrolled(event->angleDelta().y());
    QWidget::wheelEvent(event);
}

namespace {

int qtKeyToVk(int key, Qt::KeyboardModifiers mods, quint32 nativeVk) {
#if defined(Q_OS_WIN)
    if (key >= Qt::Key_A && key <= Qt::Key_Z) return 'A' + (key - Qt::Key_A);
    if (key >= Qt::Key_0 && key <= Qt::Key_9) return '0' + (key - Qt::Key_0);
    switch (key) {
        case Qt::Key_Escape: return VK_ESCAPE;
        case Qt::Key_Tab: return VK_TAB;
        case Qt::Key_Backspace: return VK_BACK;
        case Qt::Key_Return: return VK_RETURN;
        case Qt::Key_Enter: return VK_RETURN;
        case Qt::Key_Shift: return (mods & Qt::ShiftModifier) ? VK_LSHIFT : VK_LSHIFT;
        case Qt::Key_Control: return VK_LCONTROL;
        case Qt::Key_Alt: return VK_LMENU;
        case Qt::Key_AltGr: return VK_RMENU;
        case Qt::Key_Meta: return VK_LWIN;
        case Qt::Key_Space: return VK_SPACE;
        case Qt::Key_CapsLock: return VK_CAPITAL;
        case Qt::Key_NumLock: return VK_NUMLOCK;
        case Qt::Key_ScrollLock: return VK_SCROLL;
        case Qt::Key_Pause: return VK_PAUSE;
        case Qt::Key_Print: return VK_SNAPSHOT;
        case Qt::Key_Left: return VK_LEFT;
        case Qt::Key_Right: return VK_RIGHT;
        case Qt::Key_Up: return VK_UP;
        case Qt::Key_Down: return VK_DOWN;
        case Qt::Key_Delete: return VK_DELETE;
        case Qt::Key_Insert: return VK_INSERT;
        case Qt::Key_Home: return VK_HOME;
        case Qt::Key_End: return VK_END;
        case Qt::Key_PageUp: return VK_PRIOR;
        case Qt::Key_PageDown: return VK_NEXT;
        case Qt::Key_F1: return VK_F1; case Qt::Key_F2: return VK_F2;
        case Qt::Key_F3: return VK_F3; case Qt::Key_F4: return VK_F4;
        case Qt::Key_F5: return VK_F5; case Qt::Key_F6: return VK_F6;
        case Qt::Key_F7: return VK_F7; case Qt::Key_F8: return VK_F8;
        case Qt::Key_F9: return VK_F9; case Qt::Key_F10: return VK_F10;
        case Qt::Key_F11: return VK_F11; case Qt::Key_F12: return VK_F12;
        case Qt::Key_Minus: return VK_OEM_MINUS;
        case Qt::Key_Equal: return VK_OEM_PLUS;
        case Qt::Key_BracketLeft: return VK_OEM_4;
        case Qt::Key_BracketRight: return VK_OEM_6;
        case Qt::Key_Backslash: return VK_OEM_5;
        case Qt::Key_Semicolon: return VK_OEM_1;
        case Qt::Key_Apostrophe: return VK_OEM_7;
        case Qt::Key_Comma: return VK_OEM_COMMA;
        case Qt::Key_Period: return VK_OEM_PERIOD;
        case Qt::Key_Slash: return VK_OEM_2;
        case Qt::Key_QuoteLeft: return VK_OEM_3;
        default: break;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F35) return VK_F1 + (key - Qt::Key_F1);
    return nativeVk > 0 && nativeVk <= 254 ? static_cast<int>(nativeVk) : 0;
#else
    Q_UNUSED(mods);
    Q_UNUSED(nativeVk);
#endif
    return 0;
}

}  // namespace

void RemoteView::keyPressEvent(QKeyEvent* event) {
    const int vk = qtKeyToVk(event->key(), event->modifiers(), event->nativeVirtualKey());
    if (vk) emit keyToggled(vk, true);
    QWidget::keyPressEvent(event);
}

void RemoteView::keyReleaseEvent(QKeyEvent* event) {
    const int vk = qtKeyToVk(event->key(), event->modifiers(), event->nativeVirtualKey());
    if (vk) emit keyToggled(vk, false);
    QWidget::keyReleaseEvent(event);
}
