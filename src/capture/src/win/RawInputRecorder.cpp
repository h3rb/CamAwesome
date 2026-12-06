// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
// Cursor and click recorder on Raw Input. No global hooks: low-level hooks slow every input event on the
// system and are what anti-cheat software flags. Raw Input with RIDEV_INPUTSINK is read-only and per-process.
// The keyboard is read only for shortcuts: a key pressed with Ctrl, Alt or Windows held, or F1 to F24 and Esc.
// Typing (letters, digits, Shift with them, AltGr characters) is never kept, so no text or password is saved.
// Game controllers (XInput: Xbox and compatible pads) are polled on a timer for button presses, so a game
// recording can show which buttons were pressed.
#include "camawesome/capture/Capture.hpp"

#include <windows.h>
#include <Xinput.h>

#include <array>
#include <climits>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace camawesome::capture {

namespace {

class RawInputRecorder final : public InputRecorder {
public:
    ~RawInputRecorder() override { stop(); }

    void start() override
    {
        if (thread_.joinable()) {
            return;
        }
        std::mutex readyMutex;
        std::condition_variable ready;
        bool started = false;
        thread_ = std::thread([&] {
            run([&] {
                std::lock_guard lock(readyMutex);
                started = true;
                ready.notify_one();
            });
        });
        std::unique_lock lock(readyMutex);
        ready.wait(lock, [&] { return started; });
    }

    void stop() override
    {
        if (!thread_.joinable()) {
            return;
        }
        PostThreadMessageW(threadId_, WM_QUIT, 0, 0);
        thread_.join();
    }

    std::vector<InputEvent> drain() override
    {
        std::lock_guard lock(mutex_);
        std::vector<InputEvent> out;
        out.swap(events_);
        return out;
    }

private:
    template <typename Ready>
    void run(Ready&& signalReady)
    {
        threadId_ = GetCurrentThreadId();
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.lpfnWndProc = &RawInputRecorder::windowProc;
        wc.hInstance = instance;
        wc.lpszClassName = L"CamAwesomeRawInput";
        RegisterClassW(&wc);
        const HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                          instance, nullptr);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));

        RAWINPUTDEVICE mouse{};
        mouse.usUsagePage = 0x01; // generic desktop
        mouse.usUsage = 0x02;     // mouse
        mouse.dwFlags = RIDEV_INPUTSINK; // receive input while another app has focus
        mouse.hwndTarget = hwnd;
        RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
        RAWINPUTDEVICE keyboard = mouse;
        keyboard.usUsage = 0x06; // keyboard
        RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard));

        // XInput, loaded at run time: a missing DLL only means no controller buttons.
        xinput_ = LoadLibraryW(L"xinput1_4.dll");
        if (xinput_ != nullptr) {
            getState_ = reinterpret_cast<decltype(getState_)>(GetProcAddress(xinput_, "XInputGetState"));
            if (getState_ != nullptr) SetTimer(hwnd, kPadTimer, 8, nullptr); // as fast as the system timer allows
        }

        MSG msg;
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE); // create the queue before signalling
        signalReady();
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            DispatchMessageW(&msg);
        }
        mouse.dwFlags = RIDEV_REMOVE;
        mouse.hwndTarget = nullptr;
        RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
        keyboard.dwFlags = RIDEV_REMOVE;
        keyboard.hwndTarget = nullptr;
        RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard));
        KillTimer(hwnd, kPadTimer);
        DestroyWindow(hwnd);
        getState_ = nullptr;
        if (xinput_ != nullptr) FreeLibrary(xinput_);
        xinput_ = nullptr;
    }

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_INPUT) {
            auto* self = reinterpret_cast<RawInputRecorder*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (self != nullptr) {
                self->onInput(reinterpret_cast<HRAWINPUT>(lParam));
            }
        } else if (message == WM_TIMER && wParam == kPadTimer) {
            auto* self = reinterpret_cast<RawInputRecorder*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (self != nullptr) self->pollPads();
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    void onInput(HRAWINPUT handle)
    {
        RAWINPUT input{};
        UINT size = sizeof(input);
        if (GetRawInputData(handle, RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) {
            return;
        }
        if (input.header.dwType == RIM_TYPEKEYBOARD) {
            onKey(input.data.keyboard);
            return;
        }
        if (input.header.dwType != RIM_TYPEMOUSE) {
            return;
        }
        const auto now = monotonicNowNs();
        // Raw Input reports device deltas; the cursor position after ballistics is what the video shows.
        POINT pos{};
        GetCursorPos(&pos);
        const auto& m = input.data.mouse;

        std::lock_guard lock(mutex_);
        if (pos.x != lastPos_.x || pos.y != lastPos_.y) {
            events_.push_back({InputEvent::Type::Move, now, pos.x, pos.y, 0, 0});
            lastPos_ = pos;
        }
        const USHORT flags = m.usButtonFlags;
        static constexpr struct { USHORT down, up; int button; } kButtons[] = {
            {RI_MOUSE_LEFT_BUTTON_DOWN, RI_MOUSE_LEFT_BUTTON_UP, 1},
            {RI_MOUSE_RIGHT_BUTTON_DOWN, RI_MOUSE_RIGHT_BUTTON_UP, 2},
            {RI_MOUSE_MIDDLE_BUTTON_DOWN, RI_MOUSE_MIDDLE_BUTTON_UP, 3},
            {RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_4_UP, 4},
            {RI_MOUSE_BUTTON_5_DOWN, RI_MOUSE_BUTTON_5_UP, 5},
        };
        for (const auto& b : kButtons) {
            if (flags & b.down) {
                events_.push_back({InputEvent::Type::ButtonDown, now, pos.x, pos.y, b.button, 0});
            }
            if (flags & b.up) {
                events_.push_back({InputEvent::Type::ButtonUp, now, pos.x, pos.y, b.button, 0});
            }
        }
        if (flags & RI_MOUSE_WHEEL) {
            events_.push_back({InputEvent::Type::Wheel, now, pos.x, pos.y, 0,
                               static_cast<int>(static_cast<SHORT>(m.usButtonData))});
        }
    }

    // New presses on each connected controller: buttons, and a trigger pulled past half way. Asking about a
    // controller that is not there is slow, so an empty slot is only checked again every two seconds.
    void pollPads()
    {
        if (getState_ == nullptr) return;
        const auto now = monotonicNowNs();
        for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
            Pad& pad = pads_[i];
            if (!pad.connected && now < pad.retryNs) continue;
            XINPUT_STATE state{};
            if (getState_(i, &state) != ERROR_SUCCESS) {
                pad = Pad{};
                pad.retryNs = now + 2'000'000'000LL;
                continue;
            }
            int held = state.Gamepad.wButtons;
            if (state.Gamepad.bLeftTrigger > 128) held |= InputEvent::kPadLeftTrigger;
            if (state.Gamepad.bRightTrigger > 128) held |= InputEvent::kPadRightTrigger;
            // The first reading of a controller only learns what is already held.
            const int pressed = pad.connected ? held & ~pad.held : 0;
            pad.connected = true;
            pad.held = held;
            if (pressed == 0) continue;
            POINT pos{};
            GetCursorPos(&pos);
            std::lock_guard lock(mutex_);
            for (int bit = 1; bit <= InputEvent::kPadRightTrigger; bit <<= 1) {
                if ((pressed & bit) == 0) continue;
                InputEvent e{InputEvent::Type::Pad, now, pos.x, pos.y, static_cast<int>(i) + 1, 0};
                e.key = bit;
                events_.push_back(e);
            }
        }
    }

    void onKey(const RAWKEYBOARD& k)
    {
        const bool up = (k.Flags & RI_KEY_BREAK) != 0;
        const bool e0 = (k.Flags & RI_KEY_E0) != 0;
        const UINT vk = k.VKey;
        if (vk == 0 || vk == 0xFF) return; // a fake or overrun code
        int bit = 0;
        switch (vk) {
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: bit = InputEvent::kCtrl; break;
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: bit = InputEvent::kShift; break;
        case VK_LWIN: case VK_RWIN: bit = InputEvent::kWin; break;
        case VK_MENU: case VK_LMENU: case VK_RMENU:
            // Right Alt is AltGr on many layouts: it types characters (@, €, {), so it is never a shortcut.
            if (e0) {
                altGr_ = !up;
                return;
            }
            bit = InputEvent::kAlt;
            break;
        default: break;
        }
        if (bit != 0) {
            modifiers_ = up ? (modifiers_ & ~bit) : (modifiers_ | bit);
            return;
        }
        if (up) {
            if (vk == held_) held_ = 0;
            return;
        }
        if (vk == held_) return; // auto-repeat
        held_ = vk;
        const bool named = vk == VK_ESCAPE || (vk >= VK_F1 && vk <= VK_F24);
        const bool chord = (modifiers_ & (InputEvent::kCtrl | InputEvent::kAlt | InputEvent::kWin)) != 0 && !altGr_;
        if (!named && !chord) return; // typing
        POINT pos{};
        GetCursorPos(&pos);
        InputEvent e{InputEvent::Type::Key, monotonicNowNs(), pos.x, pos.y, 0, 0};
        e.key = static_cast<int>(vk);
        e.modifiers = altGr_ ? 0 : modifiers_;
        std::lock_guard lock(mutex_);
        events_.push_back(e);
    }

    static constexpr UINT_PTR kPadTimer = 1;
    struct Pad {
        bool connected = false;
        int held = 0;
        std::int64_t retryNs = 0;
    };
    HMODULE xinput_ = nullptr;
    DWORD(WINAPI* getState_)(DWORD, XINPUT_STATE*) = nullptr;
    std::array<Pad, XUSER_MAX_COUNT> pads_{};
    std::thread thread_;
    DWORD threadId_ = 0;
    int modifiers_ = 0;
    bool altGr_ = false;
    UINT held_ = 0; // the key down now, so its auto-repeats are not counted again
    std::mutex mutex_;
    std::vector<InputEvent> events_;
    POINT lastPos_{LONG_MIN, LONG_MIN};
};

} // namespace

std::unique_ptr<InputRecorder> createInputRecorder()
{
    return std::make_unique<RawInputRecorder>();
}

} // namespace camawesome::capture
