#include "keyboardhook.h"

#include "logging.h"

#include <QMetaObject>

KeyboardHook* KeyboardHook::instance_ = nullptr;

KeyboardHook::KeyboardHook(QObject* parent) : QObject(parent) {
#if defined(Q_OS_WIN)
    instance_ = this;
    hook_ = SetWindowsHookExW(WH_KEYBOARD_LL, &KeyboardHook::proc, GetModuleHandleW(nullptr), 0);
    if (!hook_) {
        Log::warn(QStringLiteral("Input"), QStringLiteral("安装低级键盘钩子失败：GetLastError=%1").arg(static_cast<quint32>(GetLastError())));
    } else {
        Log::info(QStringLiteral("Input"), QStringLiteral("低级键盘钩子已安装（远程窗口激活时捕获全部按键，含 Alt+Tab / Win / Esc / 修饰键）"));
    }
#endif
}

KeyboardHook::~KeyboardHook() {
#if defined(Q_OS_WIN)
    if (hook_) UnhookWindowsHookEx(static_cast<HHOOK>(hook_));
    if (instance_ == this) instance_ = nullptr;
#endif
}

void KeyboardHook::releaseAll() {
    if (pressed_.isEmpty()) return;
    const QList<int> keys = pressed_.values();
    pressed_.clear();
    for (int vk : keys) emit keyEvent(vk, false);
}

#if defined(Q_OS_WIN)
LRESULT CALLBACK KeyboardHook::proc(int nCode, WPARAM wParam, LPARAM lParam) {
    KeyboardHook* self = instance_;
    if (nCode == HC_ACTION && self) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        const bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        const bool isUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
        if ((isDown || isUp) && !(kb->flags & LLKHF_INJECTED)) {
            const int vk = static_cast<int>(kb->vkCode);
            const HWND fg = GetForegroundWindow();
            const HWND target = reinterpret_cast<HWND>(self->target_);
            const bool active = target && (fg == target || IsChild(target, fg));
            const bool wasPressed = self->pressed_.contains(vk);
            // Only start a key press while our window is foreground; always finish a
            // press that started inside our window, even if focus/mouse moved away.
            // A key pressed outside our window must not affect the controlled machine.
            const bool capture = isDown ? active : wasPressed;
            if (capture) {
                if (isDown) self->pressed_.insert(vk);
                else self->pressed_.remove(vk);
                // Queue to the GUI thread; keeps the hook callback fast.
                QMetaObject::invokeMethod(self, [self, vk, isDown] { emit self->keyEvent(vk, isDown); }, Qt::QueuedConnection);
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}
#endif
