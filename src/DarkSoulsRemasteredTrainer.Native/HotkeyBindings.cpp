#include "HotkeyBindings.hpp"

#include <algorithm>
#include <stdexcept>

namespace dsr {
namespace {

constexpr wchar_t settingsKey[] = L"Software\\DarkSoulsRemasteredTrainer";
constexpr wchar_t settingsValue[] = L"HotkeySettings";
constexpr DWORD settingsVersion = 4;
constexpr int version1AddItemAction = 25;
constexpr int version2AddItemAction = 26;
constexpr int version3AddItemAction = 27;
static_assert(static_cast<int>(TrainerFeature::TerrainImmunity) == version1AddItemAction);
static_assert(static_cast<int>(TrainerFeature::PlayerDamageMultiplier) == version2AddItemAction);
static_assert(static_cast<int>(TrainerFeature::StatusImmunity) == version3AddItemAction);
constexpr UINT allowedModifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT;

struct KeypadKey {
    UINT scanCode;
    UINT numeric;
    UINT navigation;
};

constexpr std::array keypadKeys{
    KeypadKey{0x52, VK_NUMPAD0, VK_INSERT},
    KeypadKey{0x4F, VK_NUMPAD1, VK_END},
    KeypadKey{0x50, VK_NUMPAD2, VK_DOWN},
    KeypadKey{0x51, VK_NUMPAD3, VK_NEXT},
    KeypadKey{0x4B, VK_NUMPAD4, VK_LEFT},
    KeypadKey{0x4C, VK_NUMPAD5, VK_CLEAR},
    KeypadKey{0x4D, VK_NUMPAD6, VK_RIGHT},
    KeypadKey{0x47, VK_NUMPAD7, VK_HOME},
    KeypadKey{0x48, VK_NUMPAD8, VK_UP},
    KeypadKey{0x49, VK_NUMPAD9, VK_PRIOR},
    KeypadKey{0x53, VK_DECIMAL, VK_DELETE},
};
constexpr std::array physicalModifiers{
    VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU, VK_LSHIFT, VK_RSHIFT, VK_LWIN, VK_RWIN,
};

// Preserve feature positions across versions. The add-item action follows the last feature.
using SettingsData = std::array<DWORD, 2 + 2 * HotkeyActionCount>;

UINT RawModifierKey(const RAWKEYBOARD& keyboard, bool extended) {
    switch (keyboard.VKey) {
    case VK_SHIFT:
        // Extended Shift transitions accompanying some keyboard packets are synthetic.
        return extended ? 0 : keyboard.MakeCode == 0x36 ? VK_RSHIFT : VK_LSHIFT;
    case VK_CONTROL: return extended ? VK_RCONTROL : VK_LCONTROL;
    case VK_MENU: return extended ? VK_RMENU : VK_LMENU;
    case VK_LSHIFT:
    case VK_RSHIFT: return extended ? 0 : keyboard.VKey;
    case VK_LCONTROL:
    case VK_RCONTROL:
    case VK_LMENU:
    case VK_RMENU:
    case VK_LWIN:
    case VK_RWIN: return keyboard.VKey;
    default: return 0;
    }
}

bool IsLetterOrDigit(UINT key) {
    return (key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9');
}

bool IsNumpadDigit(UINT key) { return key >= VK_NUMPAD0 && key <= VK_NUMPAD9; }
bool IsFunctionKey(UINT key) { return key >= VK_F1 && key <= VK_F24; }

const wchar_t* CommonKeyName(UINT key, UiLanguage language) {
    switch (key) {
    case VK_BACK: return L"Backspace";
    case VK_TAB: return L"Tab";
    case VK_RETURN: return L"Enter";
    case VK_ESCAPE: return L"Esc";
    case VK_SPACE: return L"Space";
    case VK_PRIOR: return L"Page Up";
    case VK_NEXT: return L"Page Down";
    case VK_END: return L"End";
    case VK_HOME: return L"Home";
    case VK_LEFT: return Tr(language, L"左方向键", L"Left Arrow");
    case VK_UP: return Tr(language, L"上方向键", L"Up Arrow");
    case VK_RIGHT: return Tr(language, L"右方向键", L"Right Arrow");
    case VK_DOWN: return Tr(language, L"下方向键", L"Down Arrow");
    case VK_INSERT: return L"Insert";
    case VK_DELETE: return L"Delete";
    case VK_MULTIPLY: return Tr(language, L"小键盘 *", L"Numpad *");
    case VK_ADD: return Tr(language, L"小键盘 +", L"Numpad +");
    case VK_SEPARATOR: return Tr(language, L"小键盘分隔键", L"Numpad Separator");
    case VK_SUBTRACT: return Tr(language, L"小键盘 -", L"Numpad -");
    case VK_DECIMAL: return Tr(language, L"小键盘 .", L"Numpad .");
    case VK_DIVIDE: return Tr(language, L"小键盘 /", L"Numpad /");
    default: return nullptr;
    }
}

bool IsPunctuationKey(UINT key) {
    return (key >= VK_OEM_1 && key <= VK_OEM_3) || (key >= VK_OEM_4 && key <= VK_OEM_8) || key == VK_OEM_102;
}

bool IsReserved(Hotkey hotkey) {
    const bool control = (hotkey.modifiers & MOD_CONTROL) != 0;
    const bool alt = (hotkey.modifiers & MOD_ALT) != 0;
    switch (hotkey.key) {
    case VK_TAB: return alt;
    case VK_ESCAPE: return control || alt;
    case VK_F4:
    case VK_SPACE: return alt && !control;
    case VK_DELETE: return control && alt;
    case VK_SNAPSHOT: return true;
    default: return false;
    }
}

bool IsDuplicate(const HotkeySettings& settings, int action, Hotkey binding) {
    const auto first = settings.bindings.begin();
    const auto end = first + action;
    return binding.key != 0 && std::find(first, end, binding) != end;
}

std::wstring KeyName(UINT key, UiLanguage language) {
    if (IsNumpadDigit(key)) return Tr(language, L"小键盘 ", L"Numpad ") + std::to_wstring(key - VK_NUMPAD0);
    if (IsFunctionKey(key)) return L"F" + std::to_wstring(key - VK_F1 + 1);
    if (IsLetterOrDigit(key)) return std::wstring(1, static_cast<wchar_t>(key));
    if (const auto* name = CommonKeyName(key, language)) return name;

    const UINT scanCode = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
    const LONG flags = static_cast<LONG>(((scanCode & 0xff) << 16) | ((scanCode & 0xff00) ? 1 << 24 : 0));
    std::array<wchar_t, 64> name{};
    const int length = scanCode ? GetKeyNameTextW(flags, name.data(), static_cast<int>(name.size())) : 0;
    if (length > 0) return std::wstring(name.data(), length);
    return Tr(language, L"键值 ", L"Key code ") + std::to_wstring(key);
}

} // namespace

bool UsesPhysicalHotkey(UINT key) {
    return std::ranges::any_of(keypadKeys, [key](KeypadKey entry) {
        return key == entry.numeric || key == entry.navigation;
    });
}

UINT NormalizeHotkeyKey(UINT key, UINT scanCode, bool extended) {
    if (!extended) {
        const auto match = std::ranges::find_if(keypadKeys, [key, scanCode](KeypadKey entry) {
            return scanCode == entry.scanCode && key == entry.navigation;
        });
        if (match != keypadKeys.end()) return match->numeric;
    }
    return key;
}

void PhysicalHotkeyInput::Reset() {
    for (const auto& entry : keypadKeys) {
        const bool navigationDown = GetAsyncKeyState(entry.navigation) < 0;
        // When registration is paused for a dialog, keep the identity of a still-held keypad key.
        const bool keypadUnderNavigation = navigationDown && held_[entry.numeric];
        held_[entry.numeric] = GetAsyncKeyState(entry.numeric) < 0 || keypadUnderNavigation;
        held_[entry.navigation] = navigationDown && (!keypadUnderNavigation || held_[entry.navigation]);
    }
    for (const auto key : physicalModifiers)
        held_[key] = GetAsyncKeyState(key) < 0;
}

std::optional<Hotkey> PhysicalHotkeyInput::Feed(const RAWKEYBOARD& keyboard) {
    if (keyboard.MakeCode == KEYBOARD_OVERRUN_MAKE_CODE || (keyboard.Flags & RI_KEY_E1))
        return std::nullopt;
    const bool extended = (keyboard.Flags & RI_KEY_E0) != 0;
    const bool pressed = (keyboard.Flags & RI_KEY_BREAK) == 0;
    if (const UINT modifier = RawModifierKey(keyboard, extended)) {
        held_[modifier] = pressed;
        return std::nullopt;
    }
    const UINT key = NormalizeHotkeyKey(keyboard.VKey, keyboard.MakeCode, extended);
    if (!UsesPhysicalHotkey(key)) return std::nullopt;
    const bool wasHeld = std::exchange(held_[key], pressed);
    if (!pressed || wasHeld) return std::nullopt;
    const UINT modifiers = (held_[VK_LCONTROL] || held_[VK_RCONTROL] ? MOD_CONTROL : 0)
        | (held_[VK_LMENU] || held_[VK_RMENU] ? MOD_ALT : 0)
        | (held_[VK_LSHIFT] || held_[VK_RSHIFT] ? MOD_SHIFT : 0)
        | (held_[VK_LWIN] || held_[VK_RWIN] ? MOD_WIN : 0);
    return Hotkey{modifiers, key};
}

const wchar_t* HotkeyActionName(int action, UiLanguage language) {
    if (action == AddItemHotkey) return Tr(language, L"添加物品", L"Add Item");
    if (action >= 0 && action < AddItemHotkey) return Features[action].Name(language);
    return Tr(language, L"未知功能", L"Unknown Action");
}

bool IsHotkeyActionAvailable(int action) {
    if (action == AddItemHotkey) return true;
    if (action < 0 || action >= AddItemHotkey) return false;
    using enum TrainerFeature;
    const auto feature = Features[action].id;
    return feature != PoisonImmunity && feature != BleedImmunity && feature != CurseImmunity;
}

std::wstring HotkeyLabel(Hotkey hotkey, UiLanguage language) {
    if (hotkey.key == 0) return Tr(language, L"未绑定", L"Unassigned");
    std::wstring label;
    if (hotkey.modifiers & MOD_CONTROL) label += L"Ctrl+";
    if (hotkey.modifiers & MOD_ALT) label += L"Alt+";
    if (hotkey.modifiers & MOD_SHIFT) label += L"Shift+";
    return label + KeyName(hotkey.key, language);
}

std::wstring ValidateHotkey(Hotkey hotkey, UiLanguage language) {
    if ((hotkey.modifiers & MOD_WIN) || hotkey.key == VK_LWIN || hotkey.key == VK_RWIN)
        return Tr(language, L"带 Windows 键的组合由系统保留。", L"Windows key combinations are reserved by the system.");
    if (hotkey.modifiers & ~allowedModifiers)
        return Tr(language, L"请使用 Ctrl、Alt 或 Shift 作为修饰键。", L"Use Ctrl, Alt, or Shift as modifiers.");
    if (hotkey.key == 0)
        return hotkey.modifiers == 0 ? L"" : Tr(language, L"请同时选择一个主键。", L"Choose a key to use with the modifier.");
    if (hotkey.key == VK_F12)
        return Tr(language, L"F12 由 Windows 调试器保留。", L"F12 is reserved by the Windows debugger.");
    if (IsReserved(hotkey))
        return Tr(language, L"此组合由系统使用，请选择其他快捷键。", L"This combination is reserved by the system. Choose another hotkey.");
    if (hotkey.modifiers == 0 && !IsNumpadDigit(hotkey.key) && !IsFunctionKey(hotkey.key))
        return Tr(language, L"单键快捷键可使用小键盘数字或功能键。", L"Single-key hotkeys must use a numpad digit or a function key.");
    if (!IsNumpadDigit(hotkey.key) && !IsFunctionKey(hotkey.key) && !IsLetterOrDigit(hotkey.key) &&
        !CommonKeyName(hotkey.key, language) && !IsPunctuationKey(hotkey.key))
        return Tr(language, L"请选择字母、数字、功能键或其他普通键盘按键。",
            L"Choose a letter, number, function key, or another standard keyboard key.");
    return {};
}

HotkeySettings LoadHotkeySettings() {
    SettingsData data{};
    DWORD size = sizeof(data);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, settingsValue, RRF_RT_REG_BINARY,
            nullptr, data.data(), &size) != ERROR_SUCCESS || data[1] > 1)
        return {};
    constexpr std::array addItemActions{version1AddItemAction, version2AddItemAction, version3AddItemAction, AddItemHotkey};
    static_assert(addItemActions.size() == settingsVersion);
    const DWORD version = data[0];
    if (!version || version > addItemActions.size()) return {};
    const int savedAddItemAction = addItemActions[version - 1];
    if (size != sizeof(DWORD) * (2 + 2 * (savedAddItemAction + 1))) return {};

    HotkeySettings settings;
    settings.enabled = data[1] != 0;
    for (int action = 0; action < HotkeyActionCount; ++action) {
        if (action != AddItemHotkey && action >= savedAddItemAction) continue;
        const int savedAction = action == AddItemHotkey ? savedAddItemAction : action;
        const Hotkey binding{data[2 + 2 * savedAction], data[3 + 2 * savedAction]};
        if (IsHotkeyActionAvailable(action) && ValidateHotkey(binding).empty() && !IsDuplicate(settings, action, binding))
            settings.bindings[action] = binding;
    }
    return settings;
}

void SaveHotkeySettings(const HotkeySettings& settings) {
    SettingsData data{};
    data[0] = settingsVersion;
    data[1] = settings.enabled ? 1 : 0;
    for (int action = 0; action < HotkeyActionCount; ++action) {
        const Hotkey binding = settings.bindings[action];
        if (!ValidateHotkey(binding).empty() || (binding.key != 0 && !IsHotkeyActionAvailable(action)))
            throw std::invalid_argument("存在无法保存的快捷键。请重新设置组合键。");
        if (IsDuplicate(settings, action, binding))
            throw std::invalid_argument("多个功能使用了同一快捷键。请为每个功能设置不同的组合。");
        data[2 + 2 * action] = binding.modifiers;
        data[3 + 2 * action] = binding.key;
    }

    if (RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, settingsValue, REG_BINARY,
            data.data(), sizeof(data)) != ERROR_SUCCESS)
        throw std::runtime_error("无法保存快捷键设置。");
}

} // namespace dsr
