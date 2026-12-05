#if defined(_WIN32)

#include "matrix/core/clock.hpp"
#include "matrix/core/logger.hpp"
#include "matrix/platform/platform.hpp"

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

namespace Matrix {

namespace {

std::wstring utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                                           static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return L"Matrix Engine";
    }
    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                        wide.data(), needed);
    return wide;
}

std::string wideToUtf8(const wchar_t* wide) {
    if (wide == nullptr || *wide == L'\0') {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8.data(), needed, nullptr, nullptr);
    return utf8;
}

KeyModifiers queryModifiers() noexcept {
    KeyModifiers mods = KeyModifiers::None;
    if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
        mods = mods | KeyModifiers::Shift;
    }
    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        mods = mods | KeyModifiers::Control;
    }
    if ((GetKeyState(VK_MENU) & 0x8000) != 0) {
        mods = mods | KeyModifiers::Alt;
    }
    if (((GetKeyState(VK_LWIN) & 0x8000) != 0) || ((GetKeyState(VK_RWIN) & 0x8000) != 0)) {
        mods = mods | KeyModifiers::Super;
    }
    return mods;
}

KeyCode translateWin32VirtualKey(WPARAM vk, LPARAM lParam) noexcept {
    if (vk >= 'A' && vk <= 'Z') {
        return static_cast<KeyCode>(static_cast<std::uint16_t>(KeyCode::A) + (vk - 'A'));
    }
    if (vk >= '0' && vk <= '9') {
        return static_cast<KeyCode>(static_cast<std::uint16_t>(KeyCode::Num0) + (vk - '0'));
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        return static_cast<KeyCode>(static_cast<std::uint16_t>(KeyCode::F1) + (vk - VK_F1));
    }

    const bool extended = (lParam & (1LL << 24)) != 0;
    const UINT scancode = static_cast<UINT>((lParam >> 16) & 0xFF);

    switch (vk) {
    case VK_ESCAPE: return KeyCode::Escape;
    case VK_RETURN: return KeyCode::Enter;
    case VK_TAB: return KeyCode::Tab;
    case VK_BACK: return KeyCode::Backspace;
    case VK_SPACE: return KeyCode::Space;
    case VK_INSERT: return KeyCode::Insert;
    case VK_DELETE: return KeyCode::Delete;
    case VK_HOME: return KeyCode::Home;
    case VK_END: return KeyCode::End;
    case VK_PRIOR: return KeyCode::PageUp;
    case VK_NEXT: return KeyCode::PageDown;
    case VK_LEFT: return KeyCode::Left;
    case VK_RIGHT: return KeyCode::Right;
    case VK_UP: return KeyCode::Up;
    case VK_DOWN: return KeyCode::Down;
    case VK_SHIFT: {
        const UINT mapped = MapVirtualKeyW(scancode, MAPVK_VSC_TO_VK_EX);
        return (mapped == VK_RSHIFT) ? KeyCode::RightShift : KeyCode::LeftShift;
    }
    case VK_CONTROL:
        return extended ? KeyCode::RightControl : KeyCode::LeftControl;
    case VK_MENU:
        return extended ? KeyCode::RightAlt : KeyCode::LeftAlt;
    case VK_LWIN: return KeyCode::LeftSuper;
    case VK_RWIN: return KeyCode::RightSuper;
    default:
        return KeyCode::Unknown;
    }
}

BOOL CALLBACK monitorEnumProc(HMONITOR hMonitor, HDC /*hdc*/, LPRECT /*rect*/, LPARAM lParam) {
    auto* monitors = reinterpret_cast<std::vector<MonitorInfo>*>(lParam);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMonitor, &mi)) {
        MonitorInfo info;
        info.name = wideToUtf8(mi.szDevice);
        info.x = static_cast<std::int32_t>(mi.rcMonitor.left);
        info.y = static_cast<std::int32_t>(mi.rcMonitor.top);
        info.width = static_cast<std::uint32_t>(mi.rcMonitor.right - mi.rcMonitor.left);
        info.height = static_cast<std::uint32_t>(mi.rcMonitor.bottom - mi.rcMonitor.top);
        info.dpiScale = 1.0f;
        using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        static const auto pGetDpiForMonitor = []() -> GetDpiForMonitorFn {
            HMODULE shcore = LoadLibraryW(L"Shcore.dll");
            if (shcore == nullptr) {
                return nullptr;
            }
            FARPROC proc = GetProcAddress(shcore, "GetDpiForMonitor");
            return reinterpret_cast<GetDpiForMonitorFn>(reinterpret_cast<void*>(proc));
        }();
        if (pGetDpiForMonitor != nullptr) {
            UINT dpiX = 96;
            UINT dpiY = 96;
            if (SUCCEEDED(pGetDpiForMonitor(hMonitor, 0 /*MDT_EFFECTIVE_DPI*/, &dpiX, &dpiY)) &&
                dpiX > 0) {
                info.dpiScale = static_cast<float>(dpiX) / 96.0f;
            }
        }
        info.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
        monitors->push_back(std::move(info));
    }
    return TRUE;
}

constexpr wchar_t kWindowClassName[] = L"MatrixEngineWin32WindowClass";

} // namespace

class Win32Platform;

class Win32Window final : public IWindow {
public:
    Win32Window(Win32Platform* owner, const WindowDesc& desc);
    ~Win32Window() override;

    Result<void> create(HINSTANCE hInstance, const WindowDesc& desc);

    std::uint32_t width() const noexcept override { return width_; }
    std::uint32_t height() const noexcept override { return height_; }
    float dpiScale() const noexcept override { return dpiScale_; }
    bool shouldClose() const noexcept override {
        return shouldClose_.load(std::memory_order_acquire);
    }
    void requestClose() noexcept override {
        shouldClose_.store(true, std::memory_order_release);
    }
    void setTitle(const std::string& title) override;
    Result<void> setMode(WindowMode mode) override;
    void* nativeHandle() const noexcept override { return hwnd_; }

    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
    void pushEvent(const PlatformEvent& ev);

    Win32Platform* owner_ = nullptr;
    HWND hwnd_ = nullptr;
    std::uint32_t width_ = 1280;
    std::uint32_t height_ = 720;
    float dpiScale_ = 1.0f;
    WindowMode mode_ = WindowMode::Windowed;
    WINDOWPLACEMENT savedPlacement_{};
    bool hasSavedPlacement_ = false;
    std::uint32_t capturedButtonsMask_ = 0;
    std::atomic<bool> shouldClose_{false};
};

class Win32Platform final : public IPlatform {
public:
    Win32Platform();
    ~Win32Platform() override;

    const char* backendName() const noexcept override { return "Win32"; }
    bool isHeadless() const noexcept override { return false; }

    std::vector<MonitorInfo> enumerateMonitors() const override;
    Result<std::unique_ptr<IWindow>> createWindow(const WindowDesc& desc) override;
    void pollEvents(std::vector<PlatformEvent>& outEvents) override;
    void pushSyntheticEvent(const PlatformEvent& event) override;

    void appendWindowEvent(const PlatformEvent& ev) { polledEvents_.push_back(ev); }

private:
    Result<void> ensureWindowClassRegistered();

    HINSTANCE hInstance_ = nullptr;
    bool classRegistered_ = false;
    std::vector<PlatformEvent> polledEvents_;
    std::mutex syntheticMutex_;
    std::vector<PlatformEvent> syntheticQueue_;
};

Win32Window::Win32Window(Win32Platform* owner, const WindowDesc& desc)
    : owner_(owner),
      width_(desc.width == 0 ? 1280u : desc.width),
      height_(desc.height == 0 ? 720u : desc.height),
      mode_(desc.mode) {
    savedPlacement_.length = sizeof(WINDOWPLACEMENT);
}

Win32Window::~Win32Window() {
    if (hwnd_ != nullptr) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

Result<void> Win32Window::create(HINSTANCE hInstance, const WindowDesc& desc) {
    DWORD style = WS_OVERLAPPEDWINDOW;
    if (!desc.resizable) {
        style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    }

    RECT rect{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
    AdjustWindowRectEx(&rect, style, FALSE, 0);

    const int winW = rect.right - rect.left;
    const int winH = rect.bottom - rect.top;
    const std::wstring titleW = utf8ToWide(desc.title);

    hwnd_ = CreateWindowExW(
        0,
        kWindowClassName,
        titleW.c_str(),
        style,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        winW,
        winH,
        nullptr,
        nullptr,
        hInstance,
        this);

    if (hwnd_ == nullptr) {
        const DWORD err = GetLastError();
        char errBuf[128];
        std::snprintf(errBuf, sizeof(errBuf),
                      "CreateWindowExW failed to create Win32 window (GetLastError=%lu)",
                      static_cast<unsigned long>(err));
        return Result<void>::err(ErrorCode::WindowCreationFailed, errBuf);
    }

    const UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi > 0) {
        dpiScale_ = static_cast<float>(dpi) / 96.0f;
    }

    const BOOL darkMode = TRUE;
    (void)DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));

    if (desc.mode != WindowMode::Windowed) {
        (void)setMode(desc.mode);
    }

    if (desc.visible) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
        SetForegroundWindow(hwnd_);
    }

    return Result<void>::ok();
}

void Win32Window::setTitle(const std::string& title) {
    if (hwnd_ != nullptr) {
        const std::wstring titleW = utf8ToWide(title);
        SetWindowTextW(hwnd_, titleW.c_str());
    }
}

Result<void> Win32Window::setMode(WindowMode mode) {
    if (hwnd_ == nullptr) {
        return Result<void>::err(ErrorCode::InvalidState, "Window handle is null");
    }
    if (mode == mode_) {
        return Result<void>::ok();
    }

    if (mode == WindowMode::BorderlessFullscreen || mode == WindowMode::ExclusiveFullscreen) {
        if (!hasSavedPlacement_) {
            savedPlacement_.length = sizeof(WINDOWPLACEMENT);
            hasSavedPlacement_ = GetWindowPlacement(hwnd_, &savedPlacement_) != FALSE;
        }
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY);
        if (GetMonitorInfoW(mon, &mi)) {
            const LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
            SetWindowLongPtrW(hwnd_, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
            SetWindowPos(hwnd_, HWND_TOP,
                         mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
    } else {
        const LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
        SetWindowLongPtrW(hwnd_, GWL_STYLE, style | static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
        if (hasSavedPlacement_) {
            SetWindowPlacement(hwnd_, &savedPlacement_);
        }
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }

    mode_ = mode;
    return Result<void>::ok();
}

void Win32Window::pushEvent(const PlatformEvent& ev) {
    if (owner_ != nullptr) {
        owner_->appendWindowEvent(ev);
    }
}

LRESULT Win32Window::handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_NCCREATE:
        hwnd_ = hwnd;
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    case WM_CLOSE: {
        shouldClose_.store(true, std::memory_order_release);
        PlatformEvent ev{};
        ev.type = PlatformEventType::WindowCloseRequested;
        ev.timestampNs = Clock::nowNanoseconds();
        pushEvent(ev);
        return 0;
    }
    case WM_SIZE: {
        const auto w = static_cast<std::uint32_t>(LOWORD(lParam));
        const auto h = static_cast<std::uint32_t>(HIWORD(lParam));
        width_ = w;
        height_ = h;
        PlatformEvent ev{};
        ev.type = PlatformEventType::WindowResized;
        ev.timestampNs = Clock::nowNanoseconds();
        ev.data.resize.width = w;
        ev.data.resize.height = h;
        pushEvent(ev);
        return 0;
    }
    case WM_SETFOCUS:
    case WM_KILLFOCUS: {
        PlatformEvent ev{};
        ev.type = PlatformEventType::WindowFocusChanged;
        ev.timestampNs = Clock::nowNanoseconds();
        ev.data.focus.focused = (msg == WM_SETFOCUS);
        pushEvent(ev);
        return 0;
    }
    case WM_DPICHANGED: {
        const UINT newDpi = HIWORD(wParam);
        if (newDpi > 0) {
            dpiScale_ = static_cast<float>(newDpi) / 96.0f;
            PlatformEvent ev{};
            ev.type = PlatformEventType::WindowDpiChanged;
            ev.timestampNs = Clock::nowNanoseconds();
            ev.data.dpi.scale = dpiScale_;
            pushEvent(ev);
        }
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        if (suggested != nullptr) {
            SetWindowPos(hwnd_, nullptr,
                         suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        PlatformEvent ev{};
        ev.type = PlatformEventType::KeyDown;
        ev.timestampNs = Clock::nowNanoseconds();
        ev.data.key.key = translateWin32VirtualKey(wParam, lParam);
        ev.data.key.nativeScancode = static_cast<std::uint32_t>((lParam >> 16) & 0xFF);
        ev.data.key.modifiers = queryModifiers();
        ev.data.key.repeat = (lParam & (1LL << 30)) != 0;
        pushEvent(ev);
        if (msg == WM_SYSKEYDOWN && wParam == VK_F4) {
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        return 0;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP: {
        PlatformEvent ev{};
        ev.type = PlatformEventType::KeyUp;
        ev.timestampNs = Clock::nowNanoseconds();
        ev.data.key.key = translateWin32VirtualKey(wParam, lParam);
        ev.data.key.nativeScancode = static_cast<std::uint32_t>((lParam >> 16) & 0xFF);
        ev.data.key.modifiers = queryModifiers();
        ev.data.key.repeat = false;
        pushEvent(ev);
        return 0;
    }
    case WM_CHAR: {
        if (wParam >= 32) {
            PlatformEvent ev{};
            ev.type = PlatformEventType::TextInput;
            ev.timestampNs = Clock::nowNanoseconds();
            ev.data.text.codepoint = static_cast<std::uint32_t>(wParam);
            pushEvent(ev);
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        PlatformEvent ev{};
        ev.type = PlatformEventType::MouseMoved;
        ev.timestampNs = Clock::nowNanoseconds();
        ev.data.mouseMove.x = static_cast<float>(GET_X_LPARAM(lParam));
        ev.data.mouseMove.y = static_cast<float>(GET_Y_LPARAM(lParam));
        pushEvent(ev);
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
    case WM_XBUTTONUP: {
        const bool isDown = (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN ||
                             msg == WM_MBUTTONDOWN || msg == WM_XBUTTONDOWN);
        MouseButton button = MouseButton::Left;
        if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) {
            button = MouseButton::Right;
        } else if (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP) {
            button = MouseButton::Middle;
        } else if (msg == WM_XBUTTONDOWN || msg == WM_XBUTTONUP) {
            button = (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) ? MouseButton::Button4
                                                             : MouseButton::Button5;
        }
        const std::uint32_t bit = 1u << static_cast<std::uint32_t>(button);
        if (isDown) {
            if (capturedButtonsMask_ == 0) {
                SetCapture(hwnd_);
            }
            capturedButtonsMask_ |= bit;
        } else {
            capturedButtonsMask_ &= ~bit;
            if (capturedButtonsMask_ == 0) {
                ReleaseCapture();
            }
        }
        PlatformEvent ev{};
        ev.type = isDown ? PlatformEventType::MouseButtonDown : PlatformEventType::MouseButtonUp;
        ev.timestampNs = Clock::nowNanoseconds();
        ev.data.mouseButton.button = button;
        ev.data.mouseButton.x = static_cast<float>(GET_X_LPARAM(lParam));
        ev.data.mouseButton.y = static_cast<float>(GET_Y_LPARAM(lParam));
        pushEvent(ev);
        return 0;
    }
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        const float steps = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) /
                            static_cast<float>(WHEEL_DELTA);
        PlatformEvent ev{};
        ev.type = PlatformEventType::MouseScrolled;
        ev.timestampNs = Clock::nowNanoseconds();
        ev.data.mouseScroll.deltaX = (msg == WM_MOUSEHWHEEL) ? steps : 0.0f;
        ev.data.mouseScroll.deltaY = (msg == WM_MOUSEWHEEL) ? steps : 0.0f;
        pushEvent(ev);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd_, &ps);
        if (hdc != nullptr) {
            HBRUSH bgBrush = CreateSolidBrush(RGB(20, 24, 32));
            FillRect(hdc, &ps.rcPaint, bgBrush);
            DeleteObject(bgBrush);
        }
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

namespace {

LRESULT CALLBACK win32WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    Win32Window* window = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        window = static_cast<Win32Window*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    } else {
        window = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    if (window != nullptr) {
        return window->handleMessage(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

Win32Platform::Win32Platform() : hInstance_(GetModuleHandleW(nullptr)) {
    // Enable Per-Monitor V2 DPI awareness if supported by the OS.
    (void)SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

Win32Platform::~Win32Platform() {
    if (classRegistered_) {
        UnregisterClassW(kWindowClassName, hInstance_);
        classRegistered_ = false;
    }
}

Result<void> Win32Platform::ensureWindowClassRegistered() {
    if (classRegistered_) {
        return Result<void>::ok();
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    wc.lpfnWndProc = win32WndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClassName;

    if (RegisterClassExW(&wc) == 0) {
        const DWORD err = GetLastError();
        if (err != ERROR_CLASS_ALREADY_EXISTS) {
            return Result<void>::err(ErrorCode::PlatformFailure,
                                     "RegisterClassExW failed for Matrix Engine window class");
        }
    }
    classRegistered_ = true;
    return Result<void>::ok();
}

std::vector<MonitorInfo> Win32Platform::enumerateMonitors() const {
    std::vector<MonitorInfo> monitors;
    EnumDisplayMonitors(nullptr, nullptr, monitorEnumProc, reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

Result<std::unique_ptr<IWindow>> Win32Platform::createWindow(const WindowDesc& desc) {
    auto regRes = ensureWindowClassRegistered();
    if (!regRes) {
        return Result<std::unique_ptr<IWindow>>::err(regRes.error());
    }

    auto win = std::make_unique<Win32Window>(this, desc);
    auto createRes = win->create(hInstance_, desc);
    if (!createRes) {
        return Result<std::unique_ptr<IWindow>>::err(createRes.error());
    }
    return Result<std::unique_ptr<IWindow>>::ok(std::move(win));
}

void Win32Platform::pollEvents(std::vector<PlatformEvent>& outEvents) {
    polledEvents_.clear();

    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            PlatformEvent quitEv{};
            quitEv.type = PlatformEventType::WindowCloseRequested;
            quitEv.timestampNs = Clock::nowNanoseconds();
            polledEvents_.push_back(quitEv);
        } else {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    outEvents.insert(outEvents.end(), polledEvents_.begin(), polledEvents_.end());
    polledEvents_.clear();

    std::lock_guard<std::mutex> lock(syntheticMutex_);
    outEvents.insert(outEvents.end(), syntheticQueue_.begin(), syntheticQueue_.end());
    syntheticQueue_.clear();
}

void Win32Platform::pushSyntheticEvent(const PlatformEvent& event) {
    std::lock_guard<std::mutex> lock(syntheticMutex_);
    syntheticQueue_.push_back(event);
}

Result<std::unique_ptr<IPlatform>> createNativePlatform() {
    return Result<std::unique_ptr<IPlatform>>::ok(std::make_unique<Win32Platform>());
}

} // namespace Matrix

#endif // _WIN32
