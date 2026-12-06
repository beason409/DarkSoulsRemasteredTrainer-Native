#include "HotkeyBindings.hpp"
#include "NativeFixture.hpp"

#include <algorithm>
#include <cstdio>
#include <type_traits>

namespace {
using namespace dsr;
using dsr::checks::Expect;

RAWKEYBOARD KeyEvent(USHORT key, USHORT scanCode, USHORT flags = RI_KEY_MAKE) {
    RAWKEYBOARD event{};
    event.MakeCode = scanCode;
    event.Flags = flags;
    event.VKey = key;
    event.Message = flags & RI_KEY_BREAK ? WM_KEYUP : WM_KEYDOWN;
    return event;
}

void VerifyPhysicalKeys() {
    Expect(UsesPhysicalHotkey(VK_NUMPAD1) && UsesPhysicalHotkey(VK_END)
        && UsesPhysicalHotkey(VK_DECIMAL) && UsesPhysicalHotkey(VK_DELETE)
        && !UsesPhysicalHotkey(VK_F7) && !UsesPhysicalHotkey('A'),
        "One physical input route handles keypad keys and their navigation aliases");
    Expect(NormalizeHotkeyKey(VK_NUMPAD1, 0x4F, false) == VK_NUMPAD1
        && NormalizeHotkeyKey(VK_END, 0x4F, false) == VK_NUMPAD1
        && NormalizeHotkeyKey(VK_END, 0x4F, true) == VK_END,
        "Numpad 1 is independent of Num Lock and distinct from dedicated End");
    Expect(NormalizeHotkeyKey(VK_DECIMAL, 0x53, false) == VK_DECIMAL
        && NormalizeHotkeyKey(VK_DELETE, 0x53, false) == VK_DECIMAL
        && NormalizeHotkeyKey(VK_DELETE, 0x53, true) == VK_DELETE,
        "The keypad decimal is distinct from dedicated Delete while recording a shortcut");

    PhysicalHotkeyInput input;
    Expect(input.Feed(KeyEvent(VK_END, 0x4F)) == Hotkey{0, VK_NUMPAD1},
        "A Num Lock off stroke reports the configured Numpad 1 key");
    Expect(!input.Feed(KeyEvent(VK_END, 0x4F))
        && !input.Feed(KeyEvent(VK_NUMPAD1, 0x4F)),
        "Repeated make events and virtual key changes on a held keypad key do not repeat the shortcut");
    Expect(input.Feed(KeyEvent(VK_END, 0x4F, RI_KEY_E0)) == Hotkey{0, VK_END},
        "Dedicated End is a separate physical stroke");
    Expect(!input.Feed(KeyEvent(VK_END, 0x4F, RI_KEY_E0 | RI_KEY_BREAK))
        && !input.Feed(KeyEvent(VK_NUMPAD1, 0x4F, RI_KEY_BREAK))
        && input.Feed(KeyEvent(VK_NUMPAD1, 0x4F)) == Hotkey{0, VK_NUMPAD1},
        "A physical key release rearms its shortcut across Num Lock state changes");

    PhysicalHotkeyInput chordInput;
    Expect(!chordInput.Feed(KeyEvent(VK_CONTROL, 0x1D))
        && !chordInput.Feed(KeyEvent(VK_CONTROL, 0x1D, RI_KEY_E0))
        && !chordInput.Feed(KeyEvent(VK_MENU, 0x38))
        && !chordInput.Feed(KeyEvent(VK_SHIFT, 0x2A))
        && chordInput.Feed(KeyEvent(VK_END, 0x4F)) == Hotkey{MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_NUMPAD1},
        "Raw keypad events include the currently held modifiers");
    Expect(!chordInput.Feed(KeyEvent(VK_END, 0x4F, RI_KEY_BREAK))
        && !chordInput.Feed(KeyEvent(VK_CONTROL, 0x1D, RI_KEY_BREAK))
        && !chordInput.Feed(KeyEvent(VK_MENU, 0x38, RI_KEY_BREAK))
        && !chordInput.Feed(KeyEvent(VK_SHIFT, 0x2A, RI_KEY_BREAK))
        && chordInput.Feed(KeyEvent(VK_DELETE, 0x53)) == Hotkey{MOD_CONTROL, VK_DECIMAL},
        "Releasing modifiers updates the next shortcut while a second Ctrl remains held");
    Expect(!chordInput.Feed(KeyEvent(VK_CONTROL, 0x1D, RI_KEY_BREAK | RI_KEY_E0))
        && chordInput.Feed(KeyEvent(VK_DELETE, 0x53, RI_KEY_E0)) == Hotkey{0, VK_DELETE},
        "The dedicated Delete key remains distinct from keypad decimal");
    input.Reset();
    const auto afterReset = input.Feed(KeyEvent(VK_NUMPAD1, 0x4F));
    Expect(afterReset && afterReset->key == VK_NUMPAD1,
        "Reset rearms a keypad key held when capture or a modal interrupted input");
    Expect(!input.Feed(KeyEvent(VK_F7, 0x41)),
        "An ordinary key is left to Windows global hotkey registration");
}

void VerifyWindowsRegistration() {
    using Window = std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)>;
    const auto makeWindow = [] {
        return Window(CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
            GetModuleHandleW(nullptr), nullptr), DestroyWindow);
    };
    const auto receiver = makeWindow();
    const auto second = makeWindow();
    Expect(receiver && second, "Create isolated message-only hotkey windows");

    RAWINPUTDEVICE raw{1, 6, RIDEV_INPUTSINK, receiver.get()};
    Expect(RegisterRawInputDevices(&raw, 1, sizeof(raw)), "Windows registers background keyboard input");
    std::array<RAWINPUTDEVICE, 8> devices{};
    UINT count = static_cast<UINT>(devices.size());
    const UINT result = GetRegisteredRawInputDevices(devices.data(), &count, sizeof(RAWINPUTDEVICE));
    raw.dwFlags = RIDEV_REMOVE;
    raw.hwndTarget = nullptr;
    const bool removed = RegisterRawInputDevices(&raw, 1, sizeof(raw)) != FALSE;
    Expect(removed && result <= devices.size()
        && std::any_of(devices.begin(), devices.begin() + result, [&](const RAWINPUTDEVICE& device) {
            return device.usUsagePage == 1 && device.usUsage == 6 && device.dwFlags == RIDEV_INPUTSINK
                && device.hwndTarget == receiver.get();
        }), "Windows reports the background target and accepts removal without changing the user's input devices");

    constexpr UINT modifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT;
    UINT key = VK_F20;
    while (key <= VK_F24 && !RegisterHotKey(receiver.get(), 1, modifiers, key)) {
        const DWORD error = GetLastError();
        if (error == ERROR_ACCESS_DENIED) {
            std::puts("SKIP ordinary Win32 hotkey smoke: current desktop denied global shortcut registration");
            return;
        }
        Expect(error == ERROR_HOTKEY_ALREADY_REGISTERED, "Windows reports an occupied ordinary hotkey");
        ++key;
    }
    if (key > VK_F24) {
        std::puts("SKIP ordinary Win32 hotkey smoke: all scratch shortcut combinations are occupied");
        return;
    }
    const bool duplicate = RegisterHotKey(second.get(), 1, modifiers, key) != FALSE;
    if (duplicate) UnregisterHotKey(second.get(), 1);
    const bool released = UnregisterHotKey(receiver.get(), 1) != FALSE;
    const bool reregistered = RegisterHotKey(second.get(), 1, modifiers, key) != FALSE;
    if (reregistered) UnregisterHotKey(second.get(), 1);
    Expect(!duplicate && released && reregistered, "Ordinary Windows hotkeys report conflicts and can be reassigned after release");
    std::puts("PASS ordinary Windows global shortcut registration, conflicts, and release");
}
}  // namespace

void RunHotkeyChecks() {
    VerifyPhysicalKeys();
    VerifyWindowsRegistration();
}
