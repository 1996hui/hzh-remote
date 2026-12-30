#pragma once

#include <QObject>
#include <QSet>

#if defined(Q_OS_WIN)
#include <windows.h>
#endif

// Low-level keyboard hook (Windows WH_KEYBOARD_LL). While the remote window is the
// foreground window every key — including Alt+Tab, Win, Esc and modifier keys — is
// forwarded to the controlled machine and suppressed locally. Keys that were pressed
// while active are still captured on release even if focus/mouse has left the window.
class KeyboardHook : public QObject {
    Q_OBJECT
public:
    explicit KeyboardHook(QObject* parent = nullptr);
    ~KeyboardHook() override;

    void setTargetWindow(quintptr hwnd) { target_ = hwnd; }
    void releaseAll();
    bool isInstalled() const { return hook_ != nullptr; }

signals:
    void keyEvent(int vk, bool down);

private:
#if defined(Q_OS_WIN)
    static LRESULT CALLBACK proc(int nCode, WPARAM wParam, LPARAM lParam);
#endif
    static KeyboardHook* instance_;

    void* hook_ = nullptr;
    quintptr target_ = 0;
    QSet<int> pressed_;
};
