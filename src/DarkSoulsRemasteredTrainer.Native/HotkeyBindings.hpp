#pragma once

#include "TrainerCore.hpp"

namespace dsr {

inline constexpr int AddItemHotkey = static_cast<int>(Features.size());
inline constexpr int HotkeyActionCount = AddItemHotkey + 1;

struct Hotkey {
    UINT modifiers{}, key{};
    bool operator==(const Hotkey&) const = default;
};

struct HotkeySettings {
    bool enabled = true;
    std::array<Hotkey, HotkeyActionCount> bindings{};
};

class PhysicalHotkeyInput {
public:
    void Reset();
    std::optional<Hotkey> Feed(const RAWKEYBOARD& keyboard);

private:
    std::array<bool, 256> held_{};
};

HotkeySettings LoadHotkeySettings();
void SaveHotkeySettings(const HotkeySettings& settings);
const wchar_t* HotkeyActionName(int action, UiLanguage language = UiLanguage::Chinese);
bool IsHotkeyActionAvailable(int action);
bool UsesPhysicalHotkey(UINT key);
UINT NormalizeHotkeyKey(UINT key, UINT scanCode, bool extended);
std::wstring HotkeyLabel(Hotkey hotkey, UiLanguage language = UiLanguage::Chinese);
std::wstring ValidateHotkey(Hotkey hotkey, UiLanguage language = UiLanguage::Chinese);

} // namespace dsr
