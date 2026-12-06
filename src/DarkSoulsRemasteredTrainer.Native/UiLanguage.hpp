#pragma once

namespace dsr {

enum class UiLanguage { Chinese, English };

constexpr const wchar_t* Tr(UiLanguage language, const wchar_t* chinese, const wchar_t* english) noexcept {
    return language == UiLanguage::English ? english : chinese;
}

UiLanguage LoadUiLanguage() noexcept;
bool SaveUiLanguage(UiLanguage language) noexcept;

} // namespace dsr
