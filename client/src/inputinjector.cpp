#include "inputinjector.h"

#include "logging.h"

#if defined(Q_OS_WIN)
#include <windows.h>
#endif

#include <cmath>

namespace {

#if defined(Q_OS_WIN)
void sendInput(const INPUT& input) {
    const UINT sent = SendInput(1, const_cast<INPUT*>(&input), sizeof(INPUT));
    if (sent == 0) {
        static int failCount = 0;
        failCount++;
        if (failCount == 1 || failCount % 50 == 0) {
            Log::warn(QStringLiteral("Input"), QStringLiteral("SendInput 失败（累计 %1 次）：GetLastError=%2，可能被更高权限窗口拦截")
                                                      .arg(failCount).arg(static_cast<quint32>(GetLastError())));
        }
    }
}

int mouseFlagForButton(int button, bool down) {
    switch (button) {
        case 0: return down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
        case 1: return down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
        case 2: return down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
        default: return 0;
    }
}

// Extended keys need KEYEVENTF_EXTENDEDKEY with their scan code (E0-prefixed).
bool isExtendedKey(int vk) {
    switch (vk) {
        case VK_RMENU:
        case VK_RCONTROL:
        case VK_INSERT:
        case VK_DELETE:
        case VK_HOME:
        case VK_END:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_LEFT:
        case VK_RIGHT:
        case VK_UP:
        case VK_DOWN:
        case VK_NUMLOCK:
        case VK_DIVIDE:
        case VK_RWIN:
        case VK_LWIN:
        case VK_APPS:
        case VK_SNAPSHOT:
        case VK_CANCEL:
            return true;
        default:
            return false;
    }
}
#endif

}  // namespace

InputInjector::InputInjector(QObject* parent) : QObject(parent) {}

void InputInjector::movePointer(double nx, double ny) {
#if defined(Q_OS_WIN)
    nx = std::fmin(1.0, std::fmax(0.0, nx));
    ny = std::fmin(1.0, std::fmax(0.0, ny));
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    const DWORD px = static_cast<DWORD>(std::llround(vx + nx * vw));
    const DWORD py = static_cast<DWORD>(std::llround(vy + ny * vh));
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dx = static_cast<LONG>(std::llround(nx * 65535.0));
    in.mi.dy = static_cast<LONG>(std::llround(ny * 65535.0));
    in.mi.dwFlags = MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_MOVE | MOUSEEVENTF_VIRTUALDESK;
    sendInput(in);
    Q_UNUSED(px); Q_UNUSED(py);
#endif
}

void InputInjector::button(int button, bool down) {
#if defined(Q_OS_WIN)
    const int flag = mouseFlagForButton(button, down);
    if (!flag) return;
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = static_cast<DWORD>(flag);
    sendInput(in);
#endif
}

void InputInjector::wheel(int delta) {
#if defined(Q_OS_WIN)
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = MOUSEEVENTF_WHEEL;
    in.mi.mouseData = static_cast<DWORD>(delta);
    sendInput(in);
#endif
}

void InputInjector::key(int vk, bool down) {
#if defined(Q_OS_WIN)
    if (vk < 1 || vk > 254) return;
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    // Send scan-code based events (games / DirectInput / Raw Input apps often ignore
    // virtual-key-only events). Extended keys (arrows, right ctrl/alt, win, ...) get the flag.
    const UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    in.ki.wVk = 0;
    in.ki.wScan = static_cast<WORD>(scan);
    in.ki.dwFlags = KEYEVENTF_SCANCODE;
    if (isExtendedKey(vk)) in.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    if (!down) in.ki.dwFlags |= KEYEVENTF_KEYUP;
    sendInput(in);
#endif
}

int InputInjector::lastError() {
#if defined(Q_OS_WIN)
    return static_cast<int>(GetLastError());
#else
    return 0;
#endif
}
