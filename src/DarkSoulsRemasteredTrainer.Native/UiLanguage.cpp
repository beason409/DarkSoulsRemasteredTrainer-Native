#include "UiLanguage.hpp"

#include <windows.h>

namespace dsr {
namespace {

constexpr wchar_t SettingsKey[] = L"Software\\DarkSoulsRemasteredTrainer";
constexpr wchar_t LanguageValue[] = L"UiLanguage";
constexpr DWORD EnglishValue = 1;

} // namespace

UiLanguage LoadUiLanguage() noexcept {
    DWORD value = 0;
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, SettingsKey, LanguageValue, RRF_RT_REG_DWORD,
            nullptr, &value, &bytes) == ERROR_SUCCESS && value == EnglishValue)
        return UiLanguage::English;
    return UiLanguage::Chinese;
}

bool SaveUiLanguage(UiLanguage language) noexcept {
    const DWORD value = language == UiLanguage::English ? EnglishValue : 0;
    return RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, LanguageValue, REG_DWORD,
        &value, sizeof(value)) == ERROR_SUCCESS;
}

} // namespace dsr
