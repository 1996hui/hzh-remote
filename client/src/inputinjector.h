#pragma once

#include <QObject>

// Injects mouse/keyboard input on the controlled (Windows) machine via SendInput.
class InputInjector : public QObject {
    Q_OBJECT
public:
    explicit InputInjector(QObject* parent = nullptr);

    // x, y are normalized [0,1] over the captured desktop.
    void movePointer(double nx, double ny);
    void button(int button, bool down);   // 0=left,1=right,2=middle
    void wheel(int delta);                // positive = up
    void key(int vk, bool down);          // Windows virtual-key code

    static int lastError();
};
