#include "TrainerCore.hpp"
#include "CollectionProgress.hpp"
#include "HotkeyBindings.hpp"
#include "UiErrors.hpp"
#include "UiLanguage.hpp"

#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <future>
#include <memory>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

constexpr wchar_t WindowClass[] = L"DarkSoulsRemasteredTrainer.Window";
constexpr wchar_t PanelClass[] = L"DarkSoulsRemasteredTrainer.Panel";
using dsr::UiLanguage;

struct Bilingual {
    const wchar_t* chinese;
    const wchar_t* english;
    constexpr const wchar_t* In(UiLanguage language) const { return dsr::Tr(language, chinese, english); }
};

constexpr Bilingual WindowTitle{L"黑暗之魂：重制版修改器", L"Dark Souls Remastered Trainer"};
constexpr Bilingual OfflineNote{L"请在游戏的网络设置中选择「离线启动」，然后重启游戏并载入角色。",
    L"Set Launch Setting to Start Offline, then restart the game and load your character."};
constexpr Bilingual SaveNote{L"角色数值的变更会随游戏存档保存。", L"Changes to character stats are saved by the game."};
constexpr Bilingual DropTooltip{L"提高寻宝值。掉落池触发时，获得池内全部符合条件的物品。",
    L"Raises Item Discovery and awards every eligible item when a drop pool triggers."};
constexpr wchar_t BuildNote[] = L"Steam Build 10943698 · Windows x64";
constexpr wchar_t GitHubUrl[] = L"https://github.com/beason409/DarkSoulsRemasteredTrainer-Native";
constexpr int AppIcon = 101;
constexpr UINT_PTR SessionTimer = 1, CatalogTimer = 2, SearchTimer = 3;
constexpr UINT SearchPollInterval = 15;
constexpr auto SearchDelay = std::chrono::milliseconds(65);
constexpr UINT SyncHotkeysMessage = WM_APP + 1, CommitNumberMessage = WM_APP + 2;
constexpr UINT LayoutAfterDpiMessage = WM_APP + 3;
constexpr int TabButton = 200, FeatureButton = 300, ConnectButton = 400;
constexpr int SearchEdit = 401, CategoryButton = 402, GrantButton = 403;
constexpr int HotkeysButton = 404, LanguageButton = 405, HotkeyBase = 2000;
constexpr int GitHubStarButton = 406;
constexpr int CollectionGroupButton = 407, CollectionMissingButton = 408;
constexpr int CollectionListControl = 409, CollectionSummaryControl = 410;
constexpr int InlineHotkeyButton = 700, ProbeHotkey = 1999;
constexpr COLORREF Background = RGB(22, 23, 27), Surface = RGB(34, 36, 42);
constexpr COLORREF Border = RGB(72, 74, 82), Text = RGB(244, 239, 229);
constexpr COLORREF Muted = RGB(183, 180, 175), Disabled = RGB(128, 129, 136);
constexpr COLORREF Gold = RGB(224, 186, 119), Green = RGB(166, 211, 170), Red = RGB(242, 165, 149);
constexpr Bilingual PageNames[] = {{L"战斗与探索", L"Combat & World"}, {L"资源与速度", L"Resources & Speed"},
    {L"属性编辑", L"Attributes"}, {L"添加物品", L"Add Items"}, {L"成就收集", L"Collections"}};
constexpr Bilingual CategoryNames[] = {{L"全部类别", L"All Categories"}, {L"武器", L"Weapons"}, {L"护甲", L"Armor"},
    {L"戒指", L"Rings"}, {L"道具", L"Consumables"}, {L"法术", L"Spells"}, {L"关键物品", L"Key Items"}};
constexpr Bilingual CardNames[] = {{L"生命", L"Health"}, {L"精力", L"Stamina"}, {L"持有魂", L"Souls"}};
constexpr Bilingual ColumnNames[] = {{L"物品", L"Item"}, {L"类别", L"Category"}, {L"编号", L"ID"}};
constexpr Bilingual CollectionNames[] = {{L"稀有武器", L"Rare Weapons"}, {L"全部法术", L"All Spells"},
    {L"魔法", L"Sorceries"}, {L"咒术", L"Pyromancies"}, {L"奇迹", L"Miracles"}};
constexpr Bilingual CollectionColumns[] = {{L"物品", L"Item"}, {L"类别", L"Category"}, {L"背包状态", L"In Inventory"}};
static_assert(std::size(CollectionNames) == static_cast<std::size_t>(dsr::CollectionGroup::Count));
constexpr int ItemPage = 3, CollectionPage = 4, PageCount = static_cast<int>(std::size(PageNames));
constexpr int MinimumClientWidth = 550, MinimumClientHeight = 455;

WORD DialogLanguage(UiLanguage language)
{
    return language == UiLanguage::English ? MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US)
                                          : MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED);
}

std::wstring GetText(HWND control)
{
    int length = GetWindowTextLengthW(control);
    std::wstring result(static_cast<size_t>(length) + 1, L'\0');
    result.resize(static_cast<size_t>(GetWindowTextW(control, result.data(), length + 1)));
    return result;
}

void SetText(HWND control, const std::wstring& text)
{
    if (GetText(control) != text)
        SetWindowTextW(control, text.c_str());
}

std::wstring Number(int value)
{
    std::wstring result = std::to_wstring(value);
    auto firstDigit = result.front() == L'-' ? 1 : 0;
    for (int index = static_cast<int>(result.size()) - 3; index > firstDigit; index -= 3)
        result.insert(static_cast<size_t>(index), 1, L',');
    return result;
}

std::wstring_view Trim(std::wstring_view value)
{
    while (!value.empty() && std::iswspace(value.front()))
        value.remove_prefix(1);
    while (!value.empty() && std::iswspace(value.back()))
        value.remove_suffix(1);
    return value;
}

bool EqualPath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

void Fill(HDC dc, const RECT& rect, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void Outline(HDC dc, const RECT& rect, COLORREF color)
{
    SetDCBrushColor(dc, color);
    FrameRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

// Each batch contains siblings so Windows can position them before repainting.
class ControlLayout {
    struct Placement { HWND window; int x, y, width, height; };
    std::vector<Placement> placements_;

public:
    void Move(HWND window, int x, int y, int width, int height)
    {
        placements_.push_back({window, x, y, std::max(0, width), std::max(0, height)});
    }

    void Apply() const
    {
        constexpr UINT flags = SWP_NOACTIVATE | SWP_NOZORDER;
        HDWP batch = BeginDeferWindowPos(static_cast<int>(placements_.size()));
        for (const auto& p : placements_) {
            if (!batch) break;
            batch = DeferWindowPos(batch, p.window, nullptr, p.x, p.y, p.width, p.height, flags);
        }
        if (batch && EndDeferWindowPos(batch)) return;
        for (const auto& p : placements_)
            SetWindowPos(p.window, nullptr, p.x, p.y, p.width, p.height, flags);
    }
};

bool NameContains(const std::wstring& text, std::wstring_view query)
{
    return !text.empty() && FindStringOrdinal(FIND_FROMSTART, text.data(), static_cast<int>(text.size()),
        query.data(), static_cast<int>(query.size()), TRUE) >= 0;
}

struct Query {
    std::wstring_view text;
    bool decimal = false;
    std::optional<std::uint32_t> hex;

    explicit Query(std::wstring_view value) : text(Trim(value))
    {
        std::wstring_view digits = text;
        if (digits.starts_with(L'-'))
            digits.remove_prefix(1);
        decimal = digits.find_first_not_of(L"0123456789") == digits.npos;
        if (!text.starts_with(L"0x") && !text.starts_with(L"0X"))
            return;
        digits = Trim(text.substr(2));
        std::uint32_t number = 0;
        if (digits.empty())
            return;
        for (wchar_t ch : digits) {
            int digit = ch >= L'0' && ch <= L'9' ? ch - L'0'
                : ch >= L'a' && ch <= L'f' ? ch - L'a' + 10
                : ch >= L'A' && ch <= L'F' ? ch - L'A' + 10 : -1;
            if (digit < 0 || number > 0x0FFFFFFFu)
                return;
            number = (number << 4) | static_cast<std::uint32_t>(digit);
        }
        hex = number;
    }

    bool Matches(const dsr::GameItem& item) const
    {
        if (text.empty() || NameContains(item.name, text) || NameContains(item.englishName, text))
            return true;
        auto id = static_cast<std::uint32_t>(item.id);
        if (hex && (*hex == id || *hex == (id | static_cast<std::uint32_t>(item.category))))
            return true;
        if (!decimal)
            return false;
        wchar_t number[12]{};
        int length = std::swprintf(number, std::size(number), L"%d", item.id);
        return length > 0 && std::wstring_view(number, static_cast<size_t>(length)).find(text) != text.npos;
    }
};

bool CategoryMatches(const dsr::GameItem& item, int category)
{
    switch (category) {
    case 1: return item.category == dsr::ItemCategory::Weapon;
    case 2: return item.category == dsr::ItemCategory::Armor;
    case 3: return item.category == dsr::ItemCategory::Accessory;
    case 4: return item.category == dsr::ItemCategory::Goods && !item.isSpell && !item.isKeyItem;
    case 5: return item.isSpell;
    case 6: return item.isKeyItem;
    default: return true;
    }
}

const wchar_t* CategoryName(const dsr::GameItem& item, UiLanguage language)
{
    using dsr::Tr;
    switch (item.category) {
    case dsr::ItemCategory::Weapon:
        return item.maxQuantity > 1 ? Tr(language, L"弹药", L"Ammo") : Tr(language, L"武器", L"Weapon");
    case dsr::ItemCategory::Armor: return Tr(language, L"护甲", L"Armor");
    case dsr::ItemCategory::Accessory: return Tr(language, L"戒指", L"Ring");
    default: return item.isSpell ? Tr(language, L"法术", L"Spell")
        : item.isKeyItem ? Tr(language, L"关键物品", L"Key Item") : Tr(language, L"道具", L"Consumable");
    }
}

struct NumericInput {
    HWND edit{}, arrows{};
    int minimum{}, maximum{};
    bool speed{};

    void Display(int value) const
    {
        SetText(edit, speed ? std::to_wstring(value / 10) + L"." + std::to_wstring(value % 10)
            : std::to_wstring(value));
    }

    std::optional<int> Value(bool normalizeExcess = false) const
    {
        auto text = GetText(edit);
        if (!speed)
            std::erase(text, L',');
        auto digits = Trim(text);
        auto separator = speed ? digits.find_first_of(L".,") : digits.npos;
        auto whole = digits.substr(0, separator);
        if ((whole.empty() && (separator == digits.npos || digits.size() == 1))
            || whole.find_first_not_of(L"0123456789") != whole.npos)
            return std::nullopt;
        std::int64_t value = 0;
        for (wchar_t ch : whole) {
            value = value * 10 + ch - L'0';
            if (value > maximum) break;
        }
        bool extraPrecision = false;
        if (speed) {
            value *= 10;
            if (separator != digits.npos) {
                auto fraction = digits.substr(separator + 1);
                if (!fraction.empty()) {
                    if (fraction.find_first_not_of(L"0123456789") != fraction.npos)
                        return std::nullopt;
                    value += fraction.front() - L'0';
                    extraPrecision = fraction.substr(1).find_first_not_of(L'0') != fraction.npos;
                }
            }
        }
        if (value > maximum || (value == maximum && extraPrecision)) {
            if (normalizeExcess) {
                Display(maximum);
                const int end = GetWindowTextLengthW(edit);
                SendMessageW(edit, EM_SETSEL, end, end);
            }
            return maximum;
        }
        if (value < minimum || extraPrecision)
            return std::nullopt;
        return static_cast<int>(value);
    }

    void Enable(bool enabled) const
    {
        if (edit && (IsWindowEnabled(edit) != FALSE) != enabled) {
            EnableWindow(edit, enabled);
            EnableWindow(arrows, enabled);
        }
    }
};

struct FeatureRow {
    const dsr::FeatureInfo* feature{};
    HWND label{}, button{};
    NumericInput input{};
    int page{};
    int position{};
    bool active{};
};

UINT CurrentModifiers()
{
    return (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0)
        | (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0)
        | (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0)
        | (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0 ? MOD_WIN : 0);
}

bool IsModifierKey(UINT key)
{
    return key == VK_SHIFT || key == VK_CONTROL || key == VK_MENU
        || (key >= VK_LSHIFT && key <= VK_RMENU);
}

struct CatalogResult {
    std::filesystem::path attachedExe;
    std::filesystem::path path;
    std::shared_ptr<const std::vector<dsr::GameItem>> items;
    std::string error;
};

enum class CatalogStatus { Loading, Missing, Failed, Ready };
enum class CollectionStatus { WaitingForGame, WaitingForPlayer, LoadingCatalog, CatalogUnavailable, InventoryUnavailable, Ready };

struct SearchResult {
    std::uint64_t revision;
    std::vector<size_t> matches;
};

// The callback owns its inputs. Closing the window can discard the future
// even while the operating system is still resolving an installation path.
template <class Work>
auto StartItemTask(Work work)
{
    using Task = std::packaged_task<std::invoke_result_t<Work>()>;
    auto task = std::make_unique<Task>(std::move(work));
    auto result = task->get_future();
    auto* context = task.release();
    if (!TrySubmitThreadpoolCallback([](PTP_CALLBACK_INSTANCE, void* context) {
            const std::unique_ptr<Task> pending(static_cast<Task*>(context));
            (*pending)();
        }, context, nullptr)) {
        delete context;
        throw std::runtime_error("无法启动物品后台任务，请稍后重试。");
    }
    return result;
}

struct ScopedOperation {
    bool& active;
    explicit ScopedOperation(bool& flag) : active(flag) { active = true; }
    ~ScopedOperation() { active = false; }
};

class TrainerWindow {
public:
    TrainerWindow(HINSTANCE module, UiLanguage language) : module_(module), language_(language) {}
    ~TrainerWindow()
    {
        for (HFONT font : fonts_)
            if (font) DeleteObject(font);
        if (surfaceBrush_) DeleteObject(surfaceBrush_);
        if (backgroundBrush_) DeleteObject(backgroundBrush_);
        if (emblem_) DestroyIcon(emblem_);
    }

    int Run(int show);

private:
    HINSTANCE module_{};
    UiLanguage language_;
    HWND hwnd_{};
    UINT dpi_ = 96;
    HBRUSH backgroundBrush_{}, surfaceBrush_{};
    HICON emblem_{};
    std::array<HFONT, 4> fonts_{};
    std::array<HWND, PageCount> tabs_{}, pages_{};
    std::array<int, ItemPage> rowCounts_{}, scroll_{}, previousRowHeight_{};
    std::array<RECT, 4> cards_{};
    HWND title_{}, subtitle_{}, status_{}, details_{}, connect_{}, hotkeysButton_{}, languageButton_{}, feedback_{};
    HWND githubStar_{};
    HWND tooltip_{}, dropTooltipTarget_{};
    std::array<HWND, 3> cardTitles_{}, cardValues_{};
    HWND search_{}, categoryButton_{}, list_{}, itemHint_{}, quantityLabel_{}, grant_{};
    HWND collectionGroupButton_{}, collectionMissingButton_{}, collectionSummary_{}, collectionScope_{}, collectionList_{};
    CollectionStatus collectionStatus_ = CollectionStatus::WaitingForGame;
    dsr::CollectionGroup collectionGroup_ = dsr::CollectionGroup::RareWeapons;
    bool collectionMissingOnly_ = true;
    std::vector<dsr::CollectionItemStatus> collectionEntries_;
    std::tuple<DWORD, dsr::Address, dsr::Address> collectionOwner_{};
    std::chrono::steady_clock::time_point collectionReadDue_{};
    NumericInput quantity_{};
    int page_ = 0;
    int category_ = 0;
    COLORREF feedbackColor_ = Muted;
    bool standardFeedback_ = true;
    bool filtering_ = false;
    HWND composingEdit_{};
    bool editorReturnHeld_ = false;
    bool granting_ = false;
    bool commandActive_ = false;
    bool autoConnect_ = true;
    std::vector<FeatureRow> rows_;
    std::unique_ptr<dsr::GameSession> session_;
    std::optional<dsr::SessionState> state_;
    UINT refreshInterval_ = 0;
    std::filesystem::path catalogPath_;
    CatalogStatus catalogStatus_ = CatalogStatus::Loading;
    std::future<CatalogResult> pendingCatalog_;
    std::shared_ptr<const std::vector<dsr::GameItem>> catalog_;
    std::future<SearchResult> pendingSearch_;
    std::uint64_t searchRevision_ = 0, displayedSearchRevision_ = 0;
    std::chrono::steady_clock::time_point searchDue_{};
    std::vector<size_t> matches_;
    dsr::HotkeySettings hotkeys_;
    std::array<HWND, dsr::HotkeyActionCount> hotkeyButtons_{};
    int capturingHotkey_ = -1;
    std::array<bool, dsr::HotkeyActionCount> registeredHotkeys_{};
    bool globalHotkeys_ = false;
    bool rawHotkeys_ = false;
    dsr::PhysicalHotkeyInput physicalInput_;

    int Scale(int size) const { return MulDiv(size, static_cast<int>(dpi_), 96); }
    bool English() const { return language_ == UiLanguage::English; }
    bool CatalogPageOpen() const { return page_ == ItemPage || page_ == CollectionPage; }
    const wchar_t* T(const wchar_t* chinese, const wchar_t* english) const { return dsr::Tr(language_, chinese, english); }
    const std::wstring& ItemName(const dsr::GameItem& item) const {
        return English() && !item.englishName.empty() ? item.englishName : item.name;
    }
    int Dialog(const std::wstring& text, const wchar_t* title, UINT flags) const {
        return MessageBoxExW(hwnd_, text.c_str(), title, flags, DialogLanguage(language_));
    }
    HWND Control(HWND parent, const wchar_t* type, const wchar_t* text, DWORD style, int id = 0,
        DWORD extended = 0) const;
    HWND Label(HWND parent, const wchar_t* text) const;
    HWND Button(HWND parent, const wchar_t* text, int id) const;
    HWND ReportList(HWND parent, int columns, DWORD styles, int id = 0) const;
    HWND Editor(HWND parent, DWORD style, int id = 0);
    NumericInput NumberInput(HWND parent, int minimum, int maximum, bool speed);
    void Init();
    void SetFonts();
    void SetDropTooltip(UINT message) const;
    void ApplyLanguage();
    void ToggleLanguage();
    struct FeatureLayout { int width, height, padding, rowHeight; bool stacked; };
    FeatureLayout MeasureFeatureLayout(int page) const;
    void Layout();
    void LayoutRows(int page);
    void LayoutItems();
    void LayoutCollection();
    void LayoutNumber(ControlLayout& layout, const NumericInput& input, int x, int y, int w, int h) const;
    void SelectPage(int page);
    void SelectCategory();
    std::optional<int> ChooseMenu(HWND button, std::span<const std::wstring> choices, int current);
    void SelectCollectionGroup();
    int CollectionOwned(dsr::CollectionGroup group) const;
    void RefreshCollection(bool immediate = false);
    void RenderCollection();
    void Scroll(HWND panel, int command, int delta = 0);
    void Reveal(const FeatureRow& row);
    void Paint() const;
    LRESULT DrawButton(const DRAWITEMSTRUCT& draw) const;
    LRESULT ColorControl(UINT type, HDC dc, HWND control) const;
    void ShowFeedback(std::wstring text, COLORREF color, bool standard = false);
    void ToggleConnection();
    void Disconnect();
    void Refresh();
    void UpdateControls();
    bool UseFeature(FeatureRow& row, bool confirmedByEnter = false);
    bool IsEditor(HWND control) const;
    bool HandleEditorReturn(const MSG& message);
    void CommitNumber(HWND editor);
    void ClampAttributeInput(HWND editor) const;
    void UpdateHotkeyButtons();
    void ToggleHotkeys();
    void BeginHotkeyCapture(int action);
    void EndHotkeyCapture();
    void EditHotkeyMenu(int action, LPARAM coordinates);
    bool CaptureHotkeyInput(const MSG& message);
    void SaveInlineHotkey(int action, dsr::Hotkey binding);
    bool CanRegisterHotkeys() const;
    void SyncHotkeys();
    void ReleaseHotkeys();
    std::optional<dsr::Hotkey> ReadRawHotkey(HRAWINPUT input);
    void UseHotkey(int action, dsr::Hotkey chord);
    std::filesystem::path AttachedExe() const;
    void LoadCatalog();
    void FinishCatalog();
    void QueueSearch(bool immediate = false);
    void PollSearch();
    void ShowSearchResults(SearchResult result);
    const dsr::GameItem* SelectedItem() const;
    void UpdateSelection();
    void UpdateItemHint() const;
    void UpdateItemActions() const;
    void GrantItem();
    LRESULT Notify(const NMHDR& message);
    LRESULT HandleMessage(UINT message, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK MainProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK PageProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK LanguageButtonProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
        UINT_PTR, DWORD_PTR);
    static LRESULT CALLBACK EditProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
        UINT_PTR subclass, DWORD_PTR context);
};

HWND TrainerWindow::Control(HWND parent, const wchar_t* type, const wchar_t* text,
    DWORD style, int id, DWORD extended) const
{
    HWND result = CreateWindowExW(extended, type, text, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | style,
        0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), module_, nullptr);
    if (!result)
        throw std::runtime_error("无法创建修改器界面控件。");
    return result;
}

HWND TrainerWindow::Label(HWND parent, const wchar_t* text) const
{
    return Control(parent, L"STATIC", text, SS_NOPREFIX | SS_LEFT);
}

HWND TrainerWindow::Button(HWND parent, const wchar_t* text, int id) const
{
    return Control(parent, L"BUTTON", text, WS_TABSTOP | BS_OWNERDRAW | BS_NOTIFY, id);
}

HWND TrainerWindow::ReportList(HWND parent, int columns, DWORD styles, int id) const
{
    HWND list = Control(parent, WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL
        | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER | styles, id);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    ListView_SetBkColor(list, Background);
    ListView_SetTextBkColor(list, Background);
    ListView_SetTextColor(list, Text);
    for (int index = 0; index < columns; ++index) {
        LVCOLUMNW column{};
        column.mask = LVCF_WIDTH;
        column.cx = 100;
        SendMessageW(list, LVM_INSERTCOLUMNW, index, reinterpret_cast<LPARAM>(&column));
    }
    return list;
}

HWND TrainerWindow::Editor(HWND parent, DWORD style, int id)
{
    const auto editor = Control(parent, L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | style, id);
    if (!SetWindowSubclass(editor, EditProc, 0, reinterpret_cast<DWORD_PTR>(this)))
        throw std::runtime_error("无法初始化输入框。");
    return editor;
}

NumericInput TrainerWindow::NumberInput(HWND parent, int minimum, int maximum, bool speed)
{
    NumericInput input{Editor(parent, ES_RIGHT),
        Control(parent, UPDOWN_CLASSW, L"", UDS_ARROWKEYS | UDS_NOTHOUSANDS), minimum, maximum, speed};
    SendMessageW(input.edit, EM_SETLIMITTEXT, 16, 0);
    SendMessageW(input.arrows, UDM_SETBUDDY, reinterpret_cast<WPARAM>(input.edit), 0);
    SendMessageW(input.arrows, UDM_SETRANGE32, minimum, maximum);
    input.Display(speed ? 10 : minimum);
    return input;
}

void TrainerWindow::Init()
{
    dpi_ = GetDpiForWindow(hwnd_);
    backgroundBrush_ = CreateSolidBrush(Background);
    surfaceBrush_ = CreateSolidBrush(Surface);
    emblem_ = static_cast<HICON>(LoadImageW(module_, MAKEINTRESOURCEW(AppIcon), IMAGE_ICON, 128, 128, LR_DEFAULTCOLOR));
    if (!emblem_)
        throw std::runtime_error("找不到修改器图标。");

    title_ = Label(hwnd_, L"");
    subtitle_ = Label(hwnd_, L"");
    status_ = Label(hwnd_, L"");
    details_ = Label(hwnd_, L"");
    connect_ = Button(hwnd_, L"", ConnectButton);
    hotkeysButton_ = Button(hwnd_, L"", HotkeysButton);
    languageButton_ = Button(hwnd_, L"", LanguageButton);
    if (!SetWindowSubclass(languageButton_, LanguageButtonProc, 0, 0))
        throw std::runtime_error("无法初始化语言切换按钮。");
    feedback_ = Label(hwnd_, L"");
    for (size_t i = 0; i < cardTitles_.size(); ++i) {
        cardTitles_[i] = Label(hwnd_, L"");
        cardValues_[i] = Label(hwnd_, L"—");
    }

    for (int i = 0; i < static_cast<int>(pages_.size()); ++i)
        tabs_[i] = Button(hwnd_, L"", TabButton + i);
    for (int i = 0; i < static_cast<int>(pages_.size()); ++i)
        pages_[i] = Control(hwnd_, PanelClass, L"", WS_CLIPCHILDREN | WS_CLIPSIBLINGS
            | (i < ItemPage ? WS_VSCROLL : 0), 0, WS_EX_CONTROLPARENT);

    tooltip_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr, module_, nullptr);
    rows_.reserve(dsr::Features.size());
    auto addFeature = [this](dsr::TrainerFeature id, int page) {
        const auto& feature = dsr::Features[static_cast<size_t>(id)];
        HWND parent = pages_[page];
        FeatureRow row{&feature, Label(parent, L""), nullptr, {}, page, rowCounts_[page]++};
        if (tooltip_ && id == dsr::TrainerFeature::MaxItemDiscovery) {
            SetWindowLongPtrW(row.label, GWL_STYLE, GetWindowLongPtrW(row.label, GWL_STYLE) | SS_NOTIFY);
            dropTooltipTarget_ = row.label;
            SetDropTooltip(TTM_ADDTOOLW);
        }
        if (feature.control != dsr::FeatureControl::Toggle)
            row.input = NumberInput(parent, feature.min, feature.max, feature.control == dsr::FeatureControl::Speed);
        const int action = static_cast<int>(id);
        if (dsr::IsHotkeyActionAvailable(action))
            hotkeyButtons_[action] = Button(parent, L"", InlineHotkeyButton + action);
        row.button = Button(parent, L"", FeatureButton + static_cast<int>(rows_.size()));
        rows_.push_back(row);
    };
    using enum dsr::TrainerFeature;
    for (auto feature : {InfiniteHealth, NoHit, TerrainImmunity, StatusImmunity, InfiniteMagic, InfiniteStamina,
             SetHumanity, InfiniteItems, MaxItemDiscovery, OneHitKill, PlayerDamageMultiplier})
        addFeature(feature, 0);
    for (int i = 10; i <= 13; ++i) addFeature(static_cast<dsr::TrainerFeature>(i), 1);
    addFeature(dsr::TrainerFeature::MoveSpeed, 1);
    for (int i = 14; i <= 22; ++i) addFeature(static_cast<dsr::TrainerFeature>(i), 2);

    HWND items = pages_[ItemPage];
    search_ = Editor(items, 0, SearchEdit);
    SendMessageW(search_, EM_SETLIMITTEXT, 100, 0);
    categoryButton_ = Button(items, L"", CategoryButton);
    list_ = ReportList(items, static_cast<int>(std::size(ColumnNames)), LVS_OWNERDATA);
    itemHint_ = Label(items, L"");
    quantityLabel_ = Label(items, L"");
    quantity_ = NumberInput(items, 1, 1, false);
    hotkeyButtons_[dsr::AddItemHotkey] = Button(items, L"", InlineHotkeyButton + dsr::AddItemHotkey);
    grant_ = Button(items, L"", GrantButton);

    HWND collection = pages_[CollectionPage];
    collectionGroupButton_ = Button(collection, L"", CollectionGroupButton);
    collectionMissingButton_ = Button(collection, L"", CollectionMissingButton);
    collectionSummary_ = Control(collection, L"STATIC", L"", SS_NOPREFIX | SS_LEFT, CollectionSummaryControl);
    collectionScope_ = Label(collection, L"");
    collectionList_ = ReportList(collection, static_cast<int>(std::size(CollectionColumns)), 0, CollectionListControl);
    githubStar_ = Button(hwnd_, L"", GitHubStarButton);

    SetFonts();
    SelectPage(0);
    hotkeys_ = dsr::LoadHotkeySettings();
    ApplyLanguage();
}

void TrainerWindow::SetDropTooltip(UINT message) const
{
    if (!tooltip_ || !dropTooltipTarget_) return;
    TTTOOLINFOW tip{};
    tip.cbSize = sizeof(tip);
    tip.uFlags = TTF_SUBCLASS | TTF_IDISHWND;
    tip.hwnd = GetParent(dropTooltipTarget_);
    tip.uId = reinterpret_cast<UINT_PTR>(dropTooltipTarget_);
    tip.lpszText = const_cast<wchar_t*>(DropTooltip.In(language_));
    SendMessageW(tooltip_, message, 0, reinterpret_cast<LPARAM>(&tip));
}

void TrainerWindow::ApplyLanguage()
{
    SetText(hwnd_, WindowTitle.In(language_));
    SetText(title_, T(L"黑暗之魂：重制版", L"Dark Souls Remastered"));
    SetText(subtitle_, T(L"离线单人修改器", L"Offline single-player trainer"));
    SetText(languageButton_, T(L"English", L"中文"));
    SetText(githubStar_, T(L"★ GitHub 点赞", L"★ Star on GitHub"));
    for (size_t i = 0; i < tabs_.size(); ++i)
        SetText(tabs_[i], PageNames[i].In(language_));
    for (size_t i = 0; i < cardTitles_.size(); ++i)
        SetText(cardTitles_[i], CardNames[i].In(language_));
    for (const auto& row : rows_)
        SetText(row.label, row.feature->Name(language_));
    SetDropTooltip(TTM_UPDATETIPTEXTW);

    SendMessageW(search_, EM_SETCUEBANNER, FALSE,
        reinterpret_cast<LPARAM>(T(L"搜索物品名或编号", L"Search by item name or ID")));
    SetText(categoryButton_, std::wstring(CategoryNames[category_].In(language_)) + L" ▾");
    const auto setColumns = [this](HWND list, std::span<const Bilingual> names) {
        for (std::size_t index = 0; index < names.size(); ++index) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT;
            column.pszText = const_cast<wchar_t*>(names[index].In(language_));
            SendMessageW(list, LVM_SETCOLUMNW, index, reinterpret_cast<LPARAM>(&column));
        }
    };
    setColumns(list_, ColumnNames);
    setColumns(collectionList_, CollectionColumns);
    SetText(collectionScope_, T(L"当前角色随身背包 · 本篇成就清单", L"Carried inventory · Base-game achievement requirements"));
    SetText(quantityLabel_, T(L"数量", L"Quantity"));
    SetText(grant_, T(L"添加到背包", L"Add to Inventory"));
    RenderCollection();
    UpdateItemHint();
    UpdateHotkeyButtons();
    UpdateControls();
    Layout();
}

void TrainerWindow::ToggleLanguage()
{
    if (commandActive_) return;
    EndHotkeyCapture();
    language_ = English() ? UiLanguage::Chinese : UiLanguage::English;
    standardFeedback_ = true;
    ApplyLanguage();


    if (!dsr::SaveUiLanguage(language_))
        ShowFeedback(T(L"已切换界面语言，但无法保存设置。", L"Language changed for this session. Could not save the preference."), Red);
}

void TrainerWindow::SetFonts()
{
    constexpr int sizes[] = {14, 29, 23, 13};
    auto prior = fonts_;
    for (size_t i = 0; i < fonts_.size(); ++i)
        fonts_[i] = CreateFontW(-Scale(sizes[i]), 0, 0, 0, i == 1 || i == 2 ? FW_SEMIBOLD : FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    EnumChildWindows(hwnd_, [](HWND child, LPARAM font) -> BOOL {
        SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), FALSE);
        return TRUE;
    }, reinterpret_cast<LPARAM>(fonts_[0]));
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_[1]), FALSE);
    for (HWND value : cardValues_)
        SendMessageW(value, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_[2]), FALSE);
    for (HWND child : {subtitle_, details_, feedback_, itemHint_, quantityLabel_, collectionScope_})
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_[3]), FALSE);
    if (tooltip_) SendMessageW(tooltip_, TTM_SETMAXTIPWIDTH, 0, Scale(340));
    for (HFONT font : prior)
        if (font) DeleteObject(font);
}

void TrainerWindow::LayoutNumber(ControlLayout& layout, const NumericInput& input, int x, int y, int w, int h) const
{
    const int arrowWidth = std::min(Scale(17), w / 2);
    layout.Move(input.edit, x, y, w - arrowWidth, h);
    layout.Move(input.arrows, x + w - arrowWidth, y, arrowWidth, h);
}

void TrainerWindow::Layout()
{
    if (!grant_) return;
    RECT area{};
    GetClientRect(hwnd_, &area);
    const int margin = Scale(24);
    const int width = std::max(0, static_cast<int>(area.right) - 2 * margin);
    const int left = margin, right = left + width;
    const bool compact = area.bottom < Scale(540);
    const bool showCards = area.bottom >= Scale(400);
    ControlLayout layout;
    const int hotkeysWidth = Scale(110), languageWidth = Scale(82), headerGap = Scale(8);
    const int hotkeysX = right - languageWidth - headerGap - hotkeysWidth;
    layout.Move(title_, left + Scale(69), Scale(17), width - Scale(69), Scale(35));
    layout.Move(subtitle_, left + Scale(69), Scale(56), hotkeysX - left - Scale(77), Scale(20));
    layout.Move(hotkeysButton_, hotkeysX, Scale(53), hotkeysWidth, Scale(26));
    layout.Move(languageButton_, right - languageWidth, Scale(53), languageWidth, Scale(26));

    const int statusTop = Scale(compact ? 81 : 86);
    const int statusBottom = statusTop + Scale(compact ? 52 : 60);
    cards_[0] = {left, statusTop, right, statusBottom};
    const int connectWidth = Scale(English() ? 158 : 112);
    const int connectX = right - connectWidth - Scale(14);
    const int statusTextX = left + Scale(13);
    const int statusTextWidth = connectX - statusTextX - Scale(8);
    layout.Move(status_, statusTextX, statusTop + Scale(6), statusTextWidth, Scale(21));
    layout.Move(details_, statusTextX, statusTop + Scale(28), statusTextWidth, Scale(19));
    layout.Move(connect_, connectX, statusTop + (statusBottom - statusTop - Scale(33)) / 2, connectWidth, Scale(33));

    const int cardTop = statusBottom + Scale(compact ? 8 : 10);
    const int cardBottom = cardTop + Scale(compact ? 54 : 61);
    const int gap = Scale(9), cardWidth = (width - 2 * gap) / 3;
    for (int i = 0; i < 3; ++i) {
        if (!showCards) {
            cards_[i + 1] = {};
            layout.Move(cardTitles_[i], 0, 0, 0, 0);
            layout.Move(cardValues_[i], 0, 0, 0, 0);
            continue;
        }
        const int x = left + i * (cardWidth + gap);
        const int cardRight = i == 2 ? right : x + cardWidth;
        const int textWidth = cardRight - x - 2 * Scale(13);
        const int titleTop = cardTop + Scale(compact ? 4 : 7);
        const int valueTop = titleTop + Scale(19);
        cards_[i + 1] = {x, cardTop, cardRight, cardBottom};
        layout.Move(cardTitles_[i], x + Scale(13), titleTop, textWidth, valueTop - titleTop);
        layout.Move(cardValues_[i], x + Scale(13), valueTop, textWidth, cardBottom - valueTop - Scale(2));
    }

    const int tabGap = Scale(4), tabWidth = (width - (PageCount - 1) * tabGap) / PageCount;
    const int tabTop = (showCards ? cardBottom : statusBottom) + Scale(compact ? 8 : 11);
    const int tabHeight = Scale(30);
    const int pageTop = tabTop + tabHeight + Scale(3);
    const int footer = std::max(pageTop, static_cast<int>(area.bottom) - Scale(40));
    for (int i = 0; i < PageCount; ++i) {
        const int x = left + i * (tabWidth + tabGap);
        layout.Move(tabs_[i], x, tabTop, i == PageCount - 1 ? right - x : tabWidth, tabHeight);
        layout.Move(pages_[i], left, pageTop, width, footer - pageTop - Scale(5));
    }
    const int starWidth = std::min(Scale(132), width / 3);
    layout.Move(feedback_, left, footer + Scale(3), width - starWidth - Scale(10), Scale(36));
    layout.Move(githubStar_, right - starWidth, footer + Scale(5), starWidth, Scale(28));
    layout.Apply();

    for (int page = 0; page < ItemPage; ++page)
        LayoutRows(page);
    LayoutItems();
    LayoutCollection();
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

TrainerWindow::FeatureLayout TrainerWindow::MeasureFeatureLayout(int page) const
{
    RECT client{}, outer{};
    GetClientRect(pages_[page], &client);
    GetWindowRect(pages_[page], &outer);
    // Use the same column widths when a resize causes the scrollbar to appear or disappear.
    const int gutter = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_);
    const int width = std::max(0L, std::min(client.right, outer.right - outer.left - gutter));
    const bool stacked = width < Scale(English() ? 550 : 465);
    return {width, static_cast<int>(client.bottom), Scale(10), Scale(stacked ? 54 : 32), stacked};
}

void TrainerWindow::LayoutRows(int page)
{
    const auto metrics = MeasureFeatureLayout(page);
    if (previousRowHeight_[page] && previousRowHeight_[page] != metrics.rowHeight)
        scroll_[page] = MulDiv(scroll_[page], metrics.rowHeight, previousRowHeight_[page]);
    previousRowHeight_[page] = metrics.rowHeight;

    const int fullHeight = rowCounts_[page] * metrics.rowHeight + 2 * metrics.padding;
    scroll_[page] = std::clamp(scroll_[page], 0, std::max(0, fullHeight - metrics.height));
    SCROLLINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    info.nMax = std::max(0, fullHeight - 1);
    info.nPage = static_cast<UINT>(metrics.height);
    info.nPos = scroll_[page];
    SetScrollInfo(pages_[page], SB_VERT, &info, TRUE);

    const int inset = Scale(13), gap = Scale(8);
    const int buttonWidth = std::min(Scale(88), metrics.width / 4);
    const int hotkeyWidth = std::min(Scale(138), metrics.width / 3);
    const int inputWidth = std::min(Scale(111), metrics.width / 4);
    const int buttonX = metrics.width - inset - buttonWidth;
    const int hotkeyX = buttonX - gap - hotkeyWidth;
    const int inputX = hotkeyX - gap - inputWidth;
    ControlLayout layout;
    for (const auto& row : rows_) {
        if (row.page != page) continue;
        const int y = metrics.padding + row.position * metrics.rowHeight - scroll_[page];
        const int labelRight = metrics.stacked ? metrics.width - inset : (row.input.edit ? inputX : hotkeyX) - gap;
        const int controlsY = y + (metrics.stacked ? Scale(22) : 0);
        layout.Move(row.label, inset, y + (metrics.stacked ? 0 : Scale(3)), labelRight - inset,
            Scale(metrics.stacked ? 20 : 23));
        layout.Move(row.button, buttonX, controlsY, buttonWidth, Scale(27));
        if (row.input.edit)
            LayoutNumber(layout, row.input, inputX, controlsY, inputWidth, Scale(26));
        if (HWND hotkey = hotkeyButtons_[static_cast<size_t>(row.feature->id)])
            layout.Move(hotkey, hotkeyX, controlsY, hotkeyWidth, Scale(27));
    }
    layout.Apply();
    InvalidateRect(pages_[page], nullptr, FALSE);
}

void TrainerWindow::LayoutItems()
{
    RECT area{};
    GetClientRect(pages_[ItemPage], &area);
    const int height = static_cast<int>(area.bottom);
    const int padding = Scale(11), gap = Scale(8);
    const int top = std::min(padding, height / 6), bottom = std::min(Scale(7), height / 6);
    const int controlHeight = std::min(Scale(26), std::max(0, (height - top - bottom - gap) / 2));
    const int innerWidth = std::max(0, static_cast<int>(area.right) - 2 * padding);
    const int right = padding + innerWidth;
    const int categoryWidth = std::min(Scale(130), innerWidth / 3);
    const int actionsTop = height - bottom - controlHeight;
    const int hintHeight = Scale(20);
    const int listTop = top + controlHeight + gap;
    const bool showHint = actionsTop - listTop >= Scale(112);
    const int hintTop = actionsTop - Scale(4) - hintHeight;
    const int listBottom = std::max(listTop, (showHint ? hintTop : actionsTop) - Scale(4));

    const int grantWidth = std::min(Scale(English() ? 128 : 104), innerWidth / 3);
    const int hotkeyWidth = std::min(Scale(138), innerWidth / 3);
    const int quantityWidth = std::min(Scale(71), innerWidth / 6);
    const int grantX = right - grantWidth;
    const int hotkeyX = grantX - gap - hotkeyWidth;
    const int quantityX = hotkeyX - gap - quantityWidth;
    const int quantityLabelWidth = std::min(Scale(English() ? 62 : 39), std::max(0, quantityX - padding - Scale(2)));

    ControlLayout layout;
    layout.Move(search_, padding, top, innerWidth - categoryWidth - gap, controlHeight);
    layout.Move(categoryButton_, right - categoryWidth, top, categoryWidth, controlHeight);
    layout.Move(list_, padding, listTop, innerWidth, listBottom - listTop);
    layout.Move(itemHint_, padding, showHint ? hintTop : actionsTop, innerWidth, showHint ? hintHeight : 0);
    const int labelHeight = std::min(Scale(20), controlHeight);
    layout.Move(quantityLabel_, quantityX - quantityLabelWidth - Scale(2),
        actionsTop + (controlHeight - labelHeight) / 2, quantityLabelWidth, labelHeight);
    LayoutNumber(layout, quantity_, quantityX, actionsTop, quantityWidth, controlHeight);
    layout.Move(hotkeyButtons_[dsr::AddItemHotkey], hotkeyX, actionsTop, hotkeyWidth, controlHeight);
    layout.Move(grant_, grantX, actionsTop, grantWidth, controlHeight);
    layout.Apply();

    RECT listClient{};
    GetClientRect(list_, &listClient);
    const int gutter = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_);
    const int border = GetSystemMetricsForDpi(SM_CXBORDER, dpi_);
    const int columnSpace = std::max(0, std::min(static_cast<int>(listClient.right), innerWidth - gutter - 2 * border));
    const int categoryColumn = std::min(Scale(85), columnSpace / 4);
    const int idColumn = std::min(Scale(108), columnSpace / 4);
    const std::array columns{columnSpace - categoryColumn - idColumn, categoryColumn, idColumn};
    for (int index = 0; index < static_cast<int>(columns.size()); ++index)
        if (ListView_GetColumnWidth(list_, index) != columns[index])
            ListView_SetColumnWidth(list_, index, columns[index]);
}

void TrainerWindow::LayoutCollection()
{
    RECT area{};
    GetClientRect(pages_[CollectionPage], &area);
    const int padding = Scale(11), gap = Scale(8), buttonHeight = Scale(28);
    const int width = std::max(0, static_cast<int>(area.right) - 2 * padding);
    const int right = padding + width;
    const int groupWidth = std::min(Scale(146), width / 3);
    const int filterWidth = std::min(Scale(108), width / 4);
    const int listTop = padding + buttonHeight + gap;
    const int scopeTop = std::max(listTop, static_cast<int>(area.bottom) - Scale(25));

    ControlLayout layout;
    layout.Move(collectionGroupButton_, padding, padding, groupWidth, buttonHeight);
    layout.Move(collectionMissingButton_, right - filterWidth, padding, filterWidth, buttonHeight);
    layout.Move(collectionSummary_, padding + groupWidth + gap, padding + Scale(5),
        width - groupWidth - filterWidth - 2 * gap, buttonHeight);
    layout.Move(collectionList_, padding, listTop, width, std::max(0, scopeTop - listTop - Scale(4)));
    layout.Move(collectionScope_, padding, scopeTop, width, Scale(19));
    layout.Apply();

    RECT client{};
    GetClientRect(collectionList_, &client);
    const int gutter = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_);
    const int border = GetSystemMetricsForDpi(SM_CXBORDER, dpi_);
    const int columnSpace = std::max(0, std::min(static_cast<int>(client.right), width - gutter - 2 * border));
    const int category = std::min(Scale(116), columnSpace / 4);
    const int status = std::min(Scale(111), columnSpace / 4);
    const std::array columns{columnSpace - category - status, category, status};
    for (int index = 0; index < static_cast<int>(columns.size()); ++index)
        if (ListView_GetColumnWidth(collectionList_, index) != columns[index])
            ListView_SetColumnWidth(collectionList_, index, columns[index]);
}

void TrainerWindow::SelectPage(int page)
{
    page_ = page;
    for (int i = 0; i < PageCount; ++i) {
        ShowWindow(pages_[i], i == page ? SW_SHOWNA : SW_HIDE);
        InvalidateRect(tabs_[i], nullptr, TRUE);
    }
    if (CatalogPageOpen()) LoadCatalog();
    RefreshCollection(true);
}

std::optional<int> TrainerWindow::ChooseMenu(HWND button, std::span<const std::wstring> choices, int current)
{
    if (commandActive_) return std::nullopt;
    RECT anchor{};
    if (!GetWindowRect(button, &anchor)) return std::nullopt;
    HMENU menu = CreatePopupMenu();
    if (!menu) return std::nullopt;
    for (int i = 0; i < static_cast<int>(choices.size()); ++i)
        AppendMenuW(menu, MF_STRING | (i == current ? MF_CHECKED : 0), static_cast<UINT_PTR>(i + 1), choices[i].c_str());
    int choice = 0;
    {
        const ScopedOperation selecting(commandActive_);
        ReleaseHotkeys();
        choice = TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
            anchor.left, anchor.bottom, 0, hwnd_, nullptr);
    }
    DestroyMenu(menu);
    if (choice <= 0 || choice > static_cast<int>(choices.size())) return std::nullopt;
    return choice - 1;
}

void TrainerWindow::SelectCategory()
{
    std::array<std::wstring, std::size(CategoryNames)> choices;
    for (std::size_t i = 0; i < choices.size(); ++i)
        choices[i] = CategoryNames[i].In(language_);
    if (const auto choice = ChooseMenu(categoryButton_, choices, category_)) {
        category_ = *choice;
        SetText(categoryButton_, std::wstring(CategoryNames[category_].In(language_)) + L" ▾");
        QueueSearch(true);
    }
}

void TrainerWindow::Scroll(HWND panel, int command, int delta)
{
    auto found = std::find(pages_.begin(), pages_.end(), panel);
    if (found == pages_.end() || found - pages_.begin() >= ItemPage)
        return;
    int page = static_cast<int>(found - pages_.begin());
    const int rowHeight = MeasureFeatureLayout(page).rowHeight;
    SCROLLINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = SIF_ALL;
    GetScrollInfo(panel, SB_VERT, &info);
    int position = info.nPos;
    switch (command) {
    case SB_LINEUP: position -= rowHeight; break;
    case SB_LINEDOWN: position += rowHeight; break;
    case SB_PAGEUP: position -= static_cast<int>(info.nPage); break;
    case SB_PAGEDOWN: position += static_cast<int>(info.nPage); break;
    case SB_TOP: position = 0; break;
    case SB_BOTTOM: position = info.nMax; break;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: position = info.nTrackPos; break;
    case -1: position -= MulDiv(delta, 3 * rowHeight, WHEEL_DELTA); break;
    default: return;
    }
    scroll_[page] = position;
    LayoutRows(page);
}

void TrainerWindow::Reveal(const FeatureRow& row)
{
    if (row.page != page_)
        return;
    const auto metrics = MeasureFeatureLayout(page_);
    const int y = metrics.padding + row.position * metrics.rowHeight;
    const int rowBottom = y + metrics.rowHeight - Scale(5);
    int next = scroll_[page_];
    if (y < next)
        next = y;
    else if (rowBottom > next + metrics.height)
        next = rowBottom - metrics.height;
    if (next != scroll_[page_]) {
        scroll_[page_] = next;
        LayoutRows(page_);
    }
}

void TrainerWindow::Paint() const
{
    PAINTSTRUCT paint{};
    HDC dc = BeginPaint(hwnd_, &paint);
    Fill(dc, paint.rcPaint, Background);
    for (const RECT& card : cards_)
        Fill(dc, card, Surface);
    if (emblem_)
        DrawIconEx(dc, Scale(25), Scale(16), emblem_, Scale(54), Scale(54), 0, nullptr, DI_NORMAL);
    EndPaint(hwnd_, &paint);
}

LRESULT TrainerWindow::DrawButton(const DRAWITEMSTRUCT& draw) const
{
    if (draw.CtlType != ODT_BUTTON)
        return FALSE;
    int id = static_cast<int>(draw.CtlID);
    bool enabled = (draw.itemState & ODS_DISABLED) == 0;
    bool isTab = id >= TabButton && id < TabButton + PageCount;
    bool selected = (isTab && id - TabButton == page_) || (id == CollectionMissingButton && collectionMissingOnly_);
    bool active = id >= FeatureButton && id < FeatureButton + static_cast<int>(rows_.size())
        && rows_[id - FeatureButton].active;
    int hotkey = id - InlineHotkeyButton;
    bool editing = capturingHotkey_ >= 0 && hotkey == capturingHotkey_;
    bool bound = hotkey >= 0 && hotkey < dsr::HotkeyActionCount && hotkeys_.bindings[hotkey].key;
    bool accent = id == GitHubStarButton || editing || (hotkeys_.enabled && (id == HotkeysButton || bound));
    bool prominent = enabled && (id == ConnectButton || id == GrantButton || active);
    COLORREF fill = prominent ? Gold : selected || editing ? Surface : Background;
    if (enabled && (draw.itemState & ODS_SELECTED) != 0)
        fill = prominent ? RGB(204, 165, 99) : RGB(48, 49, 57);
    Fill(draw.hDC, draw.rcItem, fill);
    Outline(draw.hDC, draw.rcItem, selected || accent ? Gold : prominent ? fill : Border);
    auto label = GetText(draw.hwndItem);
    RECT rect = draw.rcItem;
    InflateRect(&rect, -Scale(4), 0);
    SetTextColor(draw.hDC, enabled ? prominent ? Background : selected || accent ? Gold : Text : Disabled);
    SetBkMode(draw.hDC, TRANSPARENT);
    HGDIOBJ font = SelectObject(draw.hDC, fonts_[0]);
    DrawTextW(draw.hDC, label.c_str(), static_cast<int>(label.size()), &rect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if ((draw.itemState & ODS_FOCUS) != 0) {
        InflateRect(&rect, 0, -Scale(3));
        DrawFocusRect(draw.hDC, &rect);
    }
    SelectObject(draw.hDC, font);
    return TRUE;
}

LRESULT TrainerWindow::ColorControl(UINT type, HDC dc, HWND control) const
{
    wchar_t controlType[12]{};
    GetClassNameW(control, controlType, static_cast<int>(std::size(controlType)));
    bool edit = type == WM_CTLCOLOREDIT || std::wstring_view(controlType) == L"Edit";
    bool pageLabel = GetParent(control) != hwnd_;
    bool card = std::find(cardValues_.begin(), cardValues_.end(), control) != cardValues_.end()
        || std::find(cardTitles_.begin(), cardTitles_.end(), control) != cardTitles_.end();
    bool surface = !edit && (card || pageLabel || control == status_ || control == details_);
    COLORREF color = Text;
    if (control == details_ || control == itemHint_ || control == quantityLabel_
        || std::find(cardTitles_.begin(), cardTitles_.end(), control) != cardTitles_.end())
        color = Muted;
    if (control == subtitle_ || control == cardValues_[2]) color = Gold;
    if (control == status_ && state_ && state_->CanWrite()) color = Green;
    if (control == feedback_) color = feedbackColor_;
    if (edit && !IsWindowEnabled(control)) color = Disabled;
    SetTextColor(dc, color);
    SetBkColor(dc, surface ? Surface : Background);
    SetBkMode(dc, edit ? OPAQUE : TRANSPARENT);
    return reinterpret_cast<LRESULT>(surface ? surfaceBrush_ : backgroundBrush_);
}

void TrainerWindow::ShowFeedback(std::wstring text, COLORREF color, bool standard)
{
    standardFeedback_ = standard;
    if (feedbackColor_ != color) {
        feedbackColor_ = color;
        InvalidateRect(feedback_, nullptr, TRUE);
    }
    SetText(feedback_, text);
}

void TrainerWindow::ToggleConnection()
{
    if (commandActive_) return;
    try {
        if (autoConnect_) {
            if (session_) session_->DisableFeatures();
            Disconnect();
            ShowFeedback(T(L"已暂停自动连接。", L"Auto-connect paused."), Muted);
            if (CatalogPageOpen()) LoadCatalog();
        } else {
            autoConnect_ = true;
            ShowFeedback(OfflineNote.In(language_), Muted, true);
            Refresh();
        }
    } catch (const std::exception& e) {
        ShowFeedback(dsr::UiError(e.what(), language_), Red);
        UpdateControls();
    }
}

void TrainerWindow::Disconnect()
{
    autoConnect_ = false;
    ReleaseHotkeys();
    KillTimer(hwnd_, SessionTimer);
    refreshInterval_ = 0;
    state_.reset();
    session_.reset();
    UpdateControls();
}

void TrainerWindow::Refresh()
{
    if (!autoConnect_)
        return;
    if (session_ && !session_->IsRunning()) {
        ReleaseHotkeys();
        state_.reset();
        session_.reset();
        ShowFeedback(T(L"正在等待游戏重新启动。", L"Waiting for the game to restart."), Muted, true);
    }
    if (!session_) {
        try {
            if (!commandActive_)
                session_ = dsr::GameSession::Connect(true);
            if (session_) {
                ShowFeedback(OfflineNote.In(language_), Muted, true);
                if (CatalogPageOpen()) LoadCatalog();
            }
        } catch (const std::exception& e) {
            ShowFeedback(dsr::UiError(e.what(), language_), Red);
        }
        if (!session_) {
            UpdateControls();
            return;
        }
    }
    try {
        const bool wasSuspended = session_->HasSuspendedFeatures();
        session_->RefreshFeatures(state_);
        if (wasSuspended && !session_->HasSuspendedFeatures() && !session_->HasPendingOfflineRestoration()
            && std::ranges::any_of(rows_, [this](const FeatureRow& row) {
                return session_->IsFeatureActive(row.feature->id);
            }))
            ShowFeedback(T(L"已恢复载入前开启的功能。", L"Previously enabled features have been restored."), Green);
    } catch (const std::exception& e) {
        ShowFeedback(dsr::UiError(e.what(), language_), Red);
    }
    UpdateControls();
}

void TrainerWindow::UpdateControls()
{
    bool ready = state_ && state_->CanWrite();
    bool restore = state_ && state_->mode == dsr::SessionMode::Offline && state_->player;
    bool rollbackPending = session_ && session_->HasPendingOfflineRestoration();
    bool suspended = session_ && session_->HasSuspendedFeatures();
    const auto* player = state_ && state_->player ? &*state_->player : nullptr;
    SetText(connect_, session_ ? T(L"断开连接", L"Disconnect")
        : autoConnect_ ? T(L"暂停自动连接", L"Pause auto-connect") : T(L"恢复自动连接", L"Resume auto-connect"));
    SetText(cardValues_[0], player ? Number(player->health) + L" / " + Number(player->maxHealth) : L"—");
    SetText(cardValues_[1], player ? Number(player->stamina) + L" / " + Number(player->maxStamina) : L"—");
    SetText(cardValues_[2], player ? Number(player->souls) : L"—");
    if (rollbackPending) {
        SetText(status_, ready ? T(L"已连接 · 离线单人", L"Connected · Offline")
            : T(L"已连接 · 等待状态", L"Connected · Waiting"));
        SetText(details_, suspended ? T(L"等待旧角色改动恢复", L"Waiting to restore the previous character's values")
            : T(L"仍有游戏修改等待撤销", L"Some changes are still waiting to be reverted"));
    } else if (!state_) {
        SetText(status_, session_ ? T(L"已连接 · 等待状态", L"Connected · Waiting")
            : autoConnect_ ? T(L"等待游戏启动", L"Waiting for the game") : T(L"自动连接已暂停", L"Auto-connect paused"));
        SetText(details_, suspended ? T(L"已保留开关和倍率", L"Feature settings will be restored") : BuildNote);
    } else if (state_->onlineConfirmed) {
        SetText(status_, T(L"已连接 · 只读", L"Connected · Read-only"));
        SetText(details_, T(L"需要离线启动并重进游戏才能修改", L"Restart the game in offline mode to use features"));
    } else if (!player) {
        SetText(status_, T(L"已连接 · 等待角色", L"Connected · Waiting for character"));
        SetText(details_, suspended ? T(L"角色载入后恢复已选功能", L"Features resume when the character loads")
            : T(L"载入角色后显示当前数值", L"Load a character to see their current stats"));
    } else if (state_->mode != dsr::SessionMode::Offline) {
        SetText(status_, T(L"已连接 · 只读", L"Connected · Read-only"));
        SetText(details_, suspended ? T(L"确认离线后恢复已选功能", L"Features resume once offline mode is confirmed")
            : T(L"暂时无法确认离线状态", L"Offline mode could not be confirmed"));
    } else if (!ready) {
        SetText(status_, T(L"已连接 · 等待复活", L"Connected · Waiting to respawn"));
        SetText(details_, T(L"角色复活后可恢复修改", L"Features resume after the character respawns"));
    } else {
        SetText(status_, T(L"已连接 · 离线单人", L"Connected · Offline"));
        const bool pendingEffect = std::ranges::any_of(rows_, [this](const FeatureRow& row) {
            return session_->IsFeaturePending(row.feature->id);
        });
        SetText(details_, suspended ? T(L"正在恢复已选功能", L"Restoring selected features")
            : pendingEffect ? T(L"正在等待游戏刷新效果", L"Waiting for the game to apply effects") : BuildNote);
    }
    if (standardFeedback_) {
        const auto* hint = ready ? SaveNote.In(language_) : OfflineNote.In(language_);
        if (autoConnect_ && !session_)
            hint = T(L"游戏启动后自动连接。", L"The trainer connects automatically when the game starts.");
        else if (suspended)
            hint = T(L"离线角色就绪后自动恢复已选功能。", L"Features resume when an offline character is ready.");
        ShowFeedback(hint, Muted, true);
    }
    for (auto& row : rows_) {
        bool awaiting = session_ && session_->IsFeatureSuspended(row.feature->id);
        bool active = awaiting || (session_ && session_->IsFeatureActive(row.feature->id));
        bool enabled = awaiting || (active ? restore : ready);
        SetText(row.button, row.feature->IsContinuous()
            ? awaiting ? T(L"取消恢复", L"Cancel") : active ? T(L"关闭", L"Disable") : T(L"启用", L"Enable")
            : T(L"应用", L"Apply"));
        if (row.active != active) {
            row.active = active;
            InvalidateRect(row.button, nullptr, TRUE);
        }
        if ((IsWindowEnabled(row.button) != FALSE) != enabled)
            EnableWindow(row.button, enabled);
        row.input.Enable(ready && !active);
    }
    UINT interval = 0;
    if (autoConnect_)
        interval = session_ ? (suspended || session_->HasActiveFeatures() ? 150u : 500u) : 1000u;
    if (interval != refreshInterval_) {
        refreshInterval_ = interval;
        if (interval) SetTimer(hwnd_, SessionTimer, interval, nullptr);
        else KillTimer(hwnd_, SessionTimer);
    }
    UpdateItemActions();
    RefreshCollection();
}

bool TrainerWindow::UseFeature(FeatureRow& row, bool confirmedByEnter)
{
    auto* operation = session_.get();
    if (!commandActive_ && operation && operation->IsFeatureSuspended(row.feature->id)) {
        operation->CancelSuspendedFeature(row.feature->id);
        ShowFeedback(T(L"已取消恢复该功能。", L"Feature restoration canceled."), Muted);
        UpdateControls();
        return true;
    }
    if (commandActive_ || !operation || !state_ || state_->mode != dsr::SessionMode::Offline || !state_->player)
        return false;
    const ScopedOperation command(commandActive_);
    auto player = *state_->player;
    const auto& feature = *row.feature;
    const auto* featureName = feature.Name(language_);
    bool enable = !operation->IsFeatureActive(feature.id);
    int value = 0;
    if (row.input.edit) {
        auto entered = row.input.Value(true);
        if (!entered) {
            std::wstring range = row.input.speed
                ? std::to_wstring(feature.min / 10) + L"." + std::to_wstring(feature.min % 10)
                    + L"–" + std::to_wstring(feature.max / 10) + L"." + std::to_wstring(feature.max % 10)
                : Number(feature.min) + L"–" + Number(feature.max);
            ShowFeedback(T(L"请输入 ", L"Enter a value between ") + range + T(L" 范围内的数值。", L"."), Red);
            SetFocus(row.input.edit);
            return false;
        }
        value = *entered;
    }
    if (!feature.IsContinuous() && !confirmedByEnter) {
        ReleaseHotkeys();
        std::wstring message;
        if (feature.id == dsr::TrainerFeature::SetSouls) {
            message = T(L"将当前角色的魂从 ", L"Change the current character's souls from ") + Number(player.souls)
                + T(L" 设置为 ", L" to ") + Number(value) + T(L"？", L"?");
        } else {
            message = English() ? std::wstring(featureName) + L" to " + Number(value) + L"?"
                : L"将当前角色的「" + std::wstring(feature.name + 2) + L"」设置为 " + Number(value) + L"？";
        }
        message += L'\n';
        message += SaveNote.In(language_);
        if (Dialog(message, featureName, MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND) != IDOK
            || session_.get() != operation)
            return false;
    }
    bool applied = false;
    try {
        operation->SetFeature(feature.id, player, value, enable);
        applied = true;
        const auto* suffix = feature.IsContinuous()
            ? enable ? T(L"已启用。", L" enabled.") : T(L"已关闭。", L" disabled.") : T(L"已应用。", L" applied.");
        if (operation->IsFeaturePending(feature.id))
            ShowFeedback(T(L"正在等待游戏刷新效果。", L"Waiting for the game to apply effects."), Muted, true);
        else
            ShowFeedback(std::wstring(featureName) + suffix, Green);
    } catch (const std::exception& e) {
        ShowFeedback(dsr::UiError(e.what(), language_), Red);
    }
    Refresh();
    return applied;
}

bool TrainerWindow::IsEditor(HWND control) const
{
    return control && (control == search_ || control == quantity_.edit
        || std::ranges::any_of(rows_, [control](const FeatureRow& row) { return control == row.input.edit; }));
}

bool TrainerWindow::HandleEditorReturn(const MSG& message)
{
    if (message.wParam != VK_RETURN) return false;
    if (message.message == WM_KEYUP && std::exchange(editorReturnHeld_, false)) {
        PostMessageW(hwnd_, SyncHotkeysMessage, 0, 0);
        return true;
    }
    if (message.message != WM_KEYDOWN) return false;
    if (static_cast<ULONG_PTR>(message.lParam) & (1u << 30))
        return editorReturnHeld_;
    editorReturnHeld_ = false;
    if (!IsEditor(message.hwnd) || message.hwnd == search_ || GetFocus() != message.hwnd
        || composingEdit_ == message.hwnd || CurrentModifiers())
        return false;
    editorReturnHeld_ = true;
    SendMessageW(hwnd_, CommitNumberMessage, 0, reinterpret_cast<LPARAM>(message.hwnd));
    return true;
}

void TrainerWindow::CommitNumber(HWND editor)
{
    if (GetFocus() != editor || !IsWindowEnabled(editor)) return;
    if (editor == quantity_.edit) {
        const auto amount = quantity_.Value(true);
        if (!amount) {
            ShowFeedback(T(L"请输入大于零的整数数量。", L"Enter a positive whole-number quantity."), Red);
            return;
        }
        quantity_.Display(*amount);
    } else {
        const auto row = std::ranges::find_if(rows_, [editor](const FeatureRow& entry) {
            return entry.input.edit == editor;
        });
        if (row == rows_.end() || row->active || !IsWindowEnabled(row->button) || !UseFeature(*row, true))
            return;
    }
    SetFocus(hwnd_);
}

void TrainerWindow::ClampAttributeInput(HWND editor) const
{
    const auto row = std::ranges::find(rows_, editor, [](const FeatureRow& entry) { return entry.input.edit; });
    if (row != rows_.end() && dsr::IsCharacterAttribute(row->feature->id))
        row->input.Value(true);
}

void TrainerWindow::UpdateHotkeyButtons()
{
    SetText(hotkeysButton_, hotkeys_.enabled ? T(L"快捷键：开启", L"Hotkeys: On") : T(L"快捷键：关闭", L"Hotkeys: Off"));
    InvalidateRect(hotkeysButton_, nullptr, TRUE);
    for (int action = 0; action < dsr::HotkeyActionCount; ++action) {
        HWND button = hotkeyButtons_[action];
        if (!button) continue;
        const auto binding = hotkeys_.bindings[action];
        SetText(button, action == capturingHotkey_ ? T(L"请按快捷键…", L"Press a hotkey…") : binding.key
            ? dsr::HotkeyLabel(binding, language_) : T(L"设置快捷键", L"Set hotkey"));
        InvalidateRect(button, nullptr, TRUE);
    }
}

void TrainerWindow::ToggleHotkeys()
{
    if (commandActive_) return;
    EndHotkeyCapture();
    auto updated = hotkeys_;
    updated.enabled = !updated.enabled;
    dsr::SaveHotkeySettings(updated);
    ReleaseHotkeys();
    hotkeys_ = updated;
    UpdateHotkeyButtons();
    ShowFeedback(hotkeys_.enabled
        ? T(L"已启用全局快捷键。连接离线角色后生效。", L"Global hotkeys are enabled for offline characters.")
        : T(L"已停用快捷键。", L"Hotkeys disabled."), Green);
}

void TrainerWindow::BeginHotkeyCapture(int action)
{
    if (commandActive_ || !hotkeyButtons_[action]) return;
    ReleaseHotkeys();
    capturingHotkey_ = action;
    SetFocus(hotkeyButtons_[action]);
    UpdateHotkeyButtons();
    ShowFeedback(std::wstring(dsr::HotkeyActionName(action, language_))
        + T(L" · 按下快捷键，Delete 清除，Esc 取消。", L" · Press a hotkey. Delete clears it. Esc cancels."), Gold);
}

void TrainerWindow::EndHotkeyCapture()
{
    if (capturingHotkey_ < 0) return;
    capturingHotkey_ = -1;
    UpdateHotkeyButtons();
    ShowFeedback((state_ && state_->CanWrite() ? SaveNote : OfflineNote).In(language_), Muted, true);
    SyncHotkeys();
}

void TrainerWindow::EditHotkeyMenu(int action, LPARAM coordinates)
{
    if (commandActive_ || !hotkeyButtons_[action]) return;
    EndHotkeyCapture();
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    const auto binding = hotkeys_.bindings[action];
    const std::wstring edit = binding.key ? T(L"更改 ", L"Change ") + dsr::HotkeyLabel(binding, language_)
        : T(L"设置快捷键", L"Set hotkey");
    AppendMenuW(menu, MF_STRING, 1, edit.c_str());
    AppendMenuW(menu, MF_STRING | (binding.key ? MF_ENABLED : MF_GRAYED), 2, T(L"清除快捷键", L"Clear hotkey"));
    POINT point{GET_X_LPARAM(coordinates), GET_Y_LPARAM(coordinates)};
    if (coordinates == -1) {
        RECT button{};
        GetWindowRect(hotkeyButtons_[action], &button);
        point = {button.left, button.bottom};
    }
    int command = 0;
    {
        const ScopedOperation editing(commandActive_);
        ReleaseHotkeys();
        command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, point.x, point.y, 0, hwnd_, nullptr);
    }
    DestroyMenu(menu);
    if (command == 1) BeginHotkeyCapture(action);
    else if (command == 2) SaveInlineHotkey(action, {});
    SyncHotkeys();
}

bool TrainerWindow::CaptureHotkeyInput(const MSG& message)
{
    const int action = capturingHotkey_;
    if (action < 0 || message.hwnd != hotkeyButtons_[action]) return false;
    if (message.message == WM_CHAR || message.message == WM_SYSCHAR || message.message == WM_SYSKEYUP)
        return true;
    if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN) return false;
    const auto keyFlags = static_cast<ULONG_PTR>(message.lParam);
    const UINT key = dsr::NormalizeHotkeyKey(static_cast<UINT>(message.wParam),
        static_cast<UINT>((keyFlags >> 16) & 0xff), (keyFlags & (1u << 24)) != 0);
    const UINT modifiers = CurrentModifiers();
    if ((key == VK_TAB && !(modifiers & ~MOD_SHIFT)) || (key == VK_F4 && modifiers == MOD_ALT)) {
        EndHotkeyCapture();
        return false;
    }
    if (key == VK_ESCAPE && !modifiers) {
        EndHotkeyCapture();
        return true;
    }
    if (IsModifierKey(key) || (static_cast<ULONG_PTR>(message.lParam) & (1u << 30))) return true;
    if ((key == VK_DELETE || key == VK_BACK) && !modifiers)
        SaveInlineHotkey(action, {});
    else
        SaveInlineHotkey(action, {modifiers, key});
    return true;
}

void TrainerWindow::SaveInlineHotkey(int action, dsr::Hotkey binding)
{
    auto error = dsr::ValidateHotkey(binding, language_);
    if (!error.empty()) {
        ShowFeedback(error + T(L" 请重试，或按 Esc 取消。", L" Try again or press Esc to cancel."), Red);
        return;
    }
    if (binding.key) {
        for (int other = 0; other < dsr::HotkeyActionCount; ++other) {
            if (other != action && hotkeys_.bindings[other] == binding) {
                ShowFeedback(T(L"此快捷键已分配给「", L"This hotkey is assigned to “")
                    + std::wstring(dsr::HotkeyActionName(other, language_))
                    + T(L"」。请换一个组合，或先清除原绑定。", L"”. Choose another combination or clear that binding first."), Red);
                return;
            }
        }
        if (!dsr::UsesPhysicalHotkey(binding.key)) {
            if (!RegisterHotKey(hwnd_, ProbeHotkey, binding.modifiers | MOD_NOREPEAT, binding.key)) {
                ShowFeedback(T(L"Windows 无法使用 ", L"Windows could not register ") + dsr::HotkeyLabel(binding, language_)
                    + T(L"。请换一个组合。", L". Choose another combination."), Red);
                return;
            }
            UnregisterHotKey(hwnd_, ProbeHotkey);
        }
    }
    auto updated = hotkeys_;
    updated.bindings[action] = binding;
    const bool enabledWithBinding = binding.key && !updated.enabled;
    if (enabledWithBinding) updated.enabled = true;
    try {
        if (updated.bindings[action] != hotkeys_.bindings[action] || enabledWithBinding)
            dsr::SaveHotkeySettings(updated);
    } catch (const std::exception& e) {
        ShowFeedback(dsr::UiError(e.what(), language_), Red);
        return;
    }
    ReleaseHotkeys();
    hotkeys_ = updated;
    capturingHotkey_ = -1;
    UpdateHotkeyButtons();
    std::wstring name = dsr::HotkeyActionName(action, language_);
    auto feedback = binding.key ? name + T(L" 的快捷键已设为 ", L" hotkey set to ") + dsr::HotkeyLabel(binding, language_)
        + T(L"。", L".") : name + T(L" 的快捷键已清除。", L" hotkey cleared.");
    if (enabledWithBinding) feedback += T(L" 已开启全局快捷键。", L" Global hotkeys are enabled.");
    ShowFeedback(std::move(feedback), Green);
    SyncHotkeys();
}

bool TrainerWindow::CanRegisterHotkeys() const
{
    const bool active = GetForegroundWindow() == hwnd_;
    const bool editing = active && (IsEditor(GetFocus()) || (editorReturnHeld_ && GetAsyncKeyState(VK_RETURN) < 0));
    return hotkeys_.enabled && !editing && !commandActive_ && capturingHotkey_ < 0 && session_ && session_->IsRunning()
        && state_ && state_->mode == dsr::SessionMode::Offline && state_->player
        && IsWindowEnabled(hwnd_);
}

void TrainerWindow::SyncHotkeys()
{
    if (!CanRegisterHotkeys()) {
        if (globalHotkeys_) ReleaseHotkeys();
        return;
    }
    if (globalHotkeys_) return;
    globalHotkeys_ = true;
    if (std::ranges::any_of(hotkeys_.bindings, [](dsr::Hotkey binding) {
        return dsr::UsesPhysicalHotkey(binding.key);
    })) {
        const RAWINPUTDEVICE keyboard{0x01, 0x06, RIDEV_INPUTSINK, hwnd_};
        physicalInput_.Reset();
        rawHotkeys_ = RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard)) != FALSE;
    }

    const dsr::Hotkey* conflict = nullptr;
    const dsr::Hotkey* missingPhysical = nullptr;
    for (int action = 0; action < dsr::HotkeyActionCount; ++action) {
        const auto& binding = hotkeys_.bindings[action];
        if (!binding.key) continue;
        if (dsr::UsesPhysicalHotkey(binding.key)) {
            if (!rawHotkeys_ && !missingPhysical) missingPhysical = &binding;
            continue;
        }
        registeredHotkeys_[action] = RegisterHotKey(hwnd_, HotkeyBase + action,
            binding.modifiers | MOD_NOREPEAT, binding.key) != FALSE;
        if (!registeredHotkeys_[action] && !conflict) conflict = &binding;
    }
    if (missingPhysical)
        ShowFeedback(T(L"无法接收全局小键盘输入。请重新打开快捷键总开关。",
            L"Global numpad input is unavailable. Turn hotkeys off and back on."), Red);
    else if (conflict)
        ShowFeedback(T(L"快捷键 ", L"Hotkey ") + dsr::HotkeyLabel(*conflict, language_)
            + T(L" 被其他程序占用。", L" is in use by another application."), Red);
}

void TrainerWindow::ReleaseHotkeys()
{
    if (rawHotkeys_) {
        const RAWINPUTDEVICE keyboard{0x01, 0x06, RIDEV_REMOVE, nullptr};
        RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard));
        rawHotkeys_ = false;
        MSG stale{};
        while (PeekMessageW(&stale, hwnd_, WM_INPUT, WM_INPUT, PM_REMOVE))
            DefWindowProcW(stale.hwnd, stale.message, stale.wParam, stale.lParam);
    }
    for (int action = 0; action < dsr::HotkeyActionCount; ++action) {
        if (!registeredHotkeys_[action]) continue;
        UnregisterHotKey(hwnd_, HotkeyBase + action);
        registeredHotkeys_[action] = false;
    }
    globalHotkeys_ = false;
    MSG stale{};
    while (PeekMessageW(&stale, hwnd_, WM_HOTKEY, WM_HOTKEY, PM_REMOVE)) {
    }
}

std::optional<dsr::Hotkey> TrainerWindow::ReadRawHotkey(HRAWINPUT input)
{
    if (!rawHotkeys_) return std::nullopt;
    RAWINPUT data{};
    UINT size = sizeof(data);
    if (GetRawInputData(input, RID_INPUT, &data, &size, sizeof(RAWINPUTHEADER)) == UINT(-1)
        || data.header.dwType != RIM_TYPEKEYBOARD)
        return std::nullopt;
    return physicalInput_.Feed(data.data.keyboard);
}

void TrainerWindow::UseHotkey(int action, dsr::Hotkey chord)
{
    if (!CanRegisterHotkeys() || hotkeys_.bindings[action] != chord) return;
    if (action == dsr::AddItemHotkey) {
        GrantItem();
    } else {
        auto row = std::ranges::find_if(rows_, [action](const FeatureRow& entry) {
            return static_cast<int>(entry.feature->id) == action;
        });
        if (row != rows_.end() && IsWindowEnabled(row->button)) UseFeature(*row);
    }
    SyncHotkeys();
}

std::filesystem::path TrainerWindow::AttachedExe() const
{
    return session_ ? session_->ExecutablePath() : std::filesystem::path{};
}

void TrainerWindow::LoadCatalog()
{
    if (pendingCatalog_.valid())
        return;
    auto attached = AttachedExe();
    if (catalog_ && (attached.empty() || EqualPath(attached, catalogPath_))) {
        catalogStatus_ = CatalogStatus::Ready;
        UpdateItemHint();
        return;
    }
    catalogPath_.clear();
    ++searchRevision_;  // Invalidate matches from a previous catalog.
    matches_.clear();
    ListView_SetItemCountEx(list_, 0, LVSICF_NOSCROLL);
    catalog_.reset();
    UpdateItemActions();
    catalogStatus_ = CatalogStatus::Loading;
    UpdateItemHint();
    try {
        if (!SetTimer(hwnd_, CatalogTimer, 50, nullptr))
            throw std::runtime_error("无法启动物品后台任务，请稍后重试。");
        pendingCatalog_ = StartItemTask([attached = std::move(attached)] {
            CatalogResult result{attached, {}, {}, {}};
            try {
                result.path = attached.empty() ? dsr::FindInstalledExe() : attached;
                if (!result.path.empty()) result.items = dsr::LoadSharedItemCatalog(result.path);
            } catch (const std::exception& e) {
                result.error = e.what();
            }
            return result;
        });
    } catch (...) {
        KillTimer(hwnd_, CatalogTimer);
        catalogStatus_ = CatalogStatus::Failed;
        UpdateItemHint();
        throw;
    }
}

void TrainerWindow::FinishCatalog()
{
    if (!pendingCatalog_.valid()
        || pendingCatalog_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    KillTimer(hwnd_, CatalogTimer);
    CatalogResult result;
    try {
        result = pendingCatalog_.get();
    } catch (...) {
        catalogStatus_ = CatalogStatus::Failed;
        UpdateItemHint();
        throw;
    }
    if (!EqualPath(result.attachedExe, AttachedExe())) {
        if (CatalogPageOpen()) LoadCatalog();
        return;
    }
    if (!result.error.empty()) {
        catalogStatus_ = CatalogStatus::Failed;
        UpdateItemHint();
        ShowFeedback(T(L"目录读取失败。", L"Could not load the item catalog. ")
            + dsr::UiError(result.error.c_str(), language_), Red);
        return;
    }
    if (!result.items) {
        catalogStatus_ = CatalogStatus::Missing;
        UpdateItemHint();
        return;
    }
    catalog_ = std::move(result.items);
    catalogPath_ = std::move(result.path);
    catalogStatus_ = CatalogStatus::Ready;
    QueueSearch(true);
}

void TrainerWindow::SelectCollectionGroup()
{
    std::array<std::wstring, std::size(CollectionNames)> choices;
    for (std::size_t i = 0; i < choices.size(); ++i) {
        const auto group = static_cast<dsr::CollectionGroup>(i);
        const auto owned = collectionStatus_ == CollectionStatus::Ready ? Number(CollectionOwned(group)) : L"—";
        choices[i] = std::wstring(CollectionNames[i].In(language_)) + L"   " + owned + L" / "
            + Number(static_cast<int>(dsr::CollectionTargetCount(group)));
    }
    const auto choice = ChooseMenu(collectionGroupButton_, choices, static_cast<int>(collectionGroup_));
    if (!choice) return;
    collectionGroup_ = static_cast<dsr::CollectionGroup>(*choice);
    RenderCollection();
}

int TrainerWindow::CollectionOwned(dsr::CollectionGroup group) const
{
    return static_cast<int>(std::ranges::count_if(collectionEntries_, [group](const dsr::CollectionItemStatus& entry) {
        return entry.owned && dsr::InCollection(entry.group, group);
    }));
}

void TrainerWindow::RefreshCollection(bool immediate)
{
    if (page_ != CollectionPage) return;
    const auto* player = state_ && state_->player ? &*state_->player : nullptr;
    CollectionStatus status;
    std::vector<dsr::CollectionItemStatus> entries;
    if (!session_) {
        status = CollectionStatus::WaitingForGame;
    } else if (!player) {
        status = CollectionStatus::WaitingForPlayer;
    } else if (!catalog_ || !EqualPath(catalogPath_, session_->ExecutablePath())) {
        status = catalogStatus_ == CatalogStatus::Loading ? CollectionStatus::LoadingCatalog : CollectionStatus::CatalogUnavailable;
    } else {
        const auto owner = std::tuple{session_->ProcessId(), player->player, player->playerData};
        const auto now = std::chrono::steady_clock::now();
        if (!immediate && owner == collectionOwner_ && now < collectionReadDue_) return;
        collectionOwner_ = owner;
        collectionReadDue_ = now + std::chrono::seconds(1);

        status = CollectionStatus::InventoryUnavailable;
        if (const auto inventory = session_->ReadInventory(*player)) {
            status = CollectionStatus::CatalogUnavailable;
            if (auto progress = dsr::CalculateCollectionProgress(*catalog_, *inventory)) {
                entries = std::move(*progress);
                status = CollectionStatus::Ready;
            }
        }
    }
    if (status != CollectionStatus::Ready && status != CollectionStatus::InventoryUnavailable)
        collectionOwner_ = {};
    if (status == collectionStatus_ && entries == collectionEntries_) return;
    collectionStatus_ = status;
    collectionEntries_ = std::move(entries);
    RenderCollection();
}

void TrainerWindow::RenderCollection()
{
    SetText(collectionGroupButton_, std::wstring(CollectionNames[static_cast<int>(collectionGroup_)].In(language_)) + L" ▾");
    SetText(collectionMissingButton_, collectionMissingOnly_ ? T(L"仅缺少", L"Missing only") : T(L"全部条目", L"All items"));
    InvalidateRect(collectionMissingButton_, nullptr, TRUE);

    std::wstring summary;
    switch (collectionStatus_) {
    case CollectionStatus::WaitingForGame:
        summary = T(L"等待连接游戏", L"Waiting for the game");
        break;
    case CollectionStatus::WaitingForPlayer:
        summary = T(L"载入角色后核对背包", L"Load a character to check the inventory");
        break;
    case CollectionStatus::LoadingCatalog:
        summary = T(L"正在读取物品目录…", L"Loading the item catalog…");
        break;
    case CollectionStatus::CatalogUnavailable:
        summary = T(L"暂时无法核对成就物品目录", L"Could not verify the achievement catalog");
        break;
    case CollectionStatus::InventoryUnavailable:
        summary = T(L"背包暂不可核对，等待刷新", L"Inventory unavailable. Waiting to retry.");
        break;
    case CollectionStatus::Ready: {
        const int owned = CollectionOwned(collectionGroup_);
        const int total = static_cast<int>(dsr::CollectionTargetCount(collectionGroup_));
        summary = T(L"已收集 ", L"Owned ") + Number(owned) + L" / " + Number(total)
            + (owned == total ? T(L" · 已集齐", L" · Complete") : T(L" · 缺少 ", L" · Missing ") + Number(total - owned));
        break;
    }
    }
    SetText(collectionSummary_, summary);

    SendMessageW(collectionList_, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(collectionList_);
    int row = 0;
    for (const auto& entry : collectionEntries_) {
        if (!dsr::InCollection(entry.group, collectionGroup_) || (collectionMissingOnly_ && entry.owned)) continue;
        const auto& name = English() && !entry.englishName.empty() ? entry.englishName : entry.name;
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = row;
        item.pszText = const_cast<wchar_t*>(name.c_str());
        const int index = ListView_InsertItem(collectionList_, &item);
        if (index < 0) break;
        const auto* category = CollectionNames[static_cast<int>(entry.group)].In(language_);
        const auto* owned = entry.owned ? T(L"已持有", L"Owned") : T(L"缺少", L"Missing");
        ListView_SetItemText(collectionList_, index, 1, const_cast<wchar_t*>(category));
        ListView_SetItemText(collectionList_, index, 2, const_cast<wchar_t*>(owned));
        ++row;
    }
    SendMessageW(collectionList_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(collectionList_, nullptr, TRUE);
}

void TrainerWindow::QueueSearch(bool immediate)
{
    const bool wasCurrent = displayedSearchRevision_ == searchRevision_;
    ++searchRevision_;
    searchDue_ = std::chrono::steady_clock::now();
    if (!immediate) searchDue_ += SearchDelay;
    if (wasCurrent) UpdateItemActions();
    if (catalog_ && composingEdit_ != search_) {
        if (!SetTimer(hwnd_, SearchTimer, SearchPollInterval, nullptr))
            throw std::runtime_error("无法启动物品后台任务，请稍后重试。");
        if (immediate) PollSearch();
    }
}

void TrainerWindow::PollSearch()
{
    if (pendingSearch_.valid()) {
        if (pendingSearch_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        auto result = pendingSearch_.get();
        if (composingEdit_ != search_ && result.revision == searchRevision_)
            ShowSearchResults(std::move(result));
    }
    if (!catalog_ || composingEdit_ == search_ || displayedSearchRevision_ == searchRevision_) {
        KillTimer(hwnd_, SearchTimer);
        return;
    }
    if (std::chrono::steady_clock::now() < searchDue_)
        return;

    auto text = GetText(search_);
    pendingSearch_ = StartItemTask(
        [catalog = catalog_, text = std::move(text), category = category_, revision = searchRevision_] {
            const Query query(text);
            SearchResult result{revision, {}};
            result.matches.reserve(catalog->size());
            for (size_t i = 0; i < catalog->size(); ++i) {
                const auto& item = (*catalog)[i];
                if (!item.isInternal && CategoryMatches(item, category) && query.Matches(item))
                    result.matches.push_back(i);
            }
            return result;
        });
}

void TrainerWindow::ShowSearchResults(SearchResult result)
{
    filtering_ = true;
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    const int selected = ListView_GetNextItem(list_, -1, LVNI_SELECTED);
    const int focused = ListView_GetNextItem(list_, -1, LVNI_FOCUSED);
    if (selected >= 0) ListView_SetItemState(list_, selected, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (focused >= 0 && focused != selected) ListView_SetItemState(list_, focused, 0, LVIS_FOCUSED);
    matches_ = std::move(result.matches);
    displayedSearchRevision_ = result.revision;
    ListView_SetItemCountEx(list_, static_cast<int>(matches_.size()), LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
    if (!matches_.empty()) ListView_EnsureVisible(list_, 0, FALSE);
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list_, nullptr, TRUE);
    filtering_ = false;
    UpdateSelection();
}

const dsr::GameItem* TrainerWindow::SelectedItem() const
{
    if (!catalog_ || displayedSearchRevision_ != searchRevision_)
        return nullptr;
    int index = ListView_GetNextItem(list_, -1, LVNI_SELECTED);
    return index >= 0 && static_cast<size_t>(index) < matches_.size() ? &(*catalog_)[matches_[index]] : nullptr;
}

void TrainerWindow::UpdateSelection()
{
    if (filtering_)
        return;
    auto* item = SelectedItem();
    quantity_.maximum = item ? item->maxQuantity : 1;
    SendMessageW(quantity_.arrows, UDM_SETRANGE32, 1, quantity_.maximum);
    quantity_.Display(1);
    UpdateItemHint();
    UpdateItemActions();
}

void TrainerWindow::UpdateItemHint() const
{
    switch (catalogStatus_) {
    case CatalogStatus::Loading:
        SetText(itemHint_, T(L"正在读取本机物品目录…", L"Loading the local item catalog…"));
        return;
    case CatalogStatus::Missing:
        SetText(itemHint_, T(L"未找到游戏安装位置。连接游戏后可读取目录。",
            L"Connect to the game to locate its item catalog."));
        return;
    case CatalogStatus::Failed:
        SetText(itemHint_, T(L"目录读取失败。请切换页面或重新连接后重试。",
            L"Could not load the catalog. Reopen this tab or reconnect to retry."));
        return;
    case CatalogStatus::Ready:
        break;
    }
    if (const auto* item = SelectedItem()) {
        SetText(itemHint_, ItemName(*item) + T(L" · 每次最多添加 ", L" · Max per grant: ")
            + Number(item->maxQuantity) + T(L" 个", L""));
    } else if (displayedSearchRevision_ != searchRevision_) {
        SetText(itemHint_, T(L"正在搜索…", L"Searching…"));
    } else if (matches_.empty()) {
        SetText(itemHint_, T(L"没有匹配的物品。", L"No matching items."));
    } else {
        SetText(itemHint_, T(L"显示 ", L"Showing ") + Number(static_cast<int>(matches_.size()))
            + T(L" 个物品", matches_.size() == 1 ? L" item" : L" items"));
    }
}

void TrainerWindow::UpdateItemActions() const
{
    bool selected = SelectedItem() != nullptr && !granting_;
    bool enabled = selected && state_ && state_->CanWrite() && session_
        && EqualPath(catalogPath_, session_->ExecutablePath());
    if ((IsWindowEnabled(grant_) != FALSE) != enabled) EnableWindow(grant_, enabled);
    quantity_.Enable(selected);
}

void TrainerWindow::GrantItem()
{
    auto* operation = session_.get();
    auto* selection = SelectedItem();
    if (commandActive_ || granting_ || !operation || !selection || !state_ || !state_->CanWrite()
        || !EqualPath(catalogPath_, operation->ExecutablePath()))
        return;
    const ScopedOperation command(commandActive_);
    auto amount = quantity_.Value(true);
    if (!amount) {
        ShowFeedback(T(L"请输入大于零的整数数量。", L"Enter a positive whole-number quantity."), Red);
        SetFocus(quantity_.edit);
        return;
    }
    dsr::GameItem item = *selection;
    auto player = *state_->player;
    ReleaseHotkeys();
    granting_ = true;
    UpdateItemActions();
    try {
        auto receipt = operation->GrantItem(item, *amount, player);
        const auto& name = ItemName(receipt.item);
        if (receipt.accepted == 0) {
            ShowFeedback(name + T(L"已达到持有上限。", L" is already at its carry limit."), Muted);
        } else if (receipt.added > 0) {
            ShowFeedback(T(L"已添加「", L"Added ") + name + T(L"」×", L" × ") + Number(receipt.added)
                + T(L"，背包现有 ", L". Inventory total: ") + Number(receipt.quantityAfter) + T(L" 个。", L"."), Green);
        } else {
            ShowFeedback(T(L"背包中的「", L"Inventory quantity for ") + name
                + T(L"」数量未改变。", L" stayed the same."), Muted);
        }
    } catch (const std::exception& e) {
        ShowFeedback(dsr::UiError(e.what(), language_), Red);
    }
    granting_ = false;
    Refresh();
}

LRESULT TrainerWindow::Notify(const NMHDR& message)
{
    if (message.hwndFrom == list_) {
        if (message.code == LVN_GETDISPINFOW) {
            auto& info = *reinterpret_cast<NMLVDISPINFOW*>(const_cast<NMHDR*>(&message));
            if ((info.item.mask & LVIF_TEXT) && info.item.pszText && info.item.cchTextMax > 0) {
                std::wstring_view value;
                wchar_t id[16];
                if (catalog_ && info.item.iItem >= 0 && static_cast<size_t>(info.item.iItem) < matches_.size()) {
                    const auto& item = (*catalog_)[matches_[info.item.iItem]];
                    if (info.item.iSubItem == 0) {
                        value = ItemName(item);
                    } else if (info.item.iSubItem == 1) {
                        value = CategoryName(item, language_);
                    } else {
                        const int length = std::swprintf(id, std::size(id), L"%d", item.id);
                        if (length > 0) value = {id, static_cast<size_t>(length)};
                    }
                }
                int length = std::min(static_cast<int>(value.size()), info.item.cchTextMax - 1);
                if (length > 0) value.copy(info.item.pszText, static_cast<size_t>(length));
                info.item.pszText[length] = L'\0';
            }
        } else if (message.code == LVN_ITEMCHANGED) {
            const auto& change = *reinterpret_cast<const NMLISTVIEW*>(&message);
            if (((change.uNewState ^ change.uOldState) & LVIS_SELECTED) != 0)
                UpdateSelection();
        } else if (message.code == LVN_ODSTATECHANGED) {
            const auto& change = *reinterpret_cast<const NMLVODSTATECHANGE*>(&message);
            if (((change.uNewState ^ change.uOldState) & LVIS_SELECTED) != 0)
                UpdateSelection();
        }
        return 0;
    }
    if (message.code == UDN_DELTAPOS) {
        const NumericInput* input = &quantity_;
        if (message.hwndFrom != quantity_.arrows) {
            auto row = std::find_if(rows_.begin(), rows_.end(), [&](const FeatureRow& candidate) {
                return candidate.input.arrows == message.hwndFrom;
            });
            if (row == rows_.end()) return 0;
            input = &row->input;
        }
        auto& change = *reinterpret_cast<const NMUPDOWN*>(&message);
        int current = input->Value().value_or(input->minimum);
        auto adjusted = static_cast<std::int64_t>(current) + change.iDelta;
        input->Display(static_cast<int>(std::clamp(adjusted,
            static_cast<std::int64_t>(input->minimum), static_cast<std::int64_t>(input->maximum))));
        return 1;
    }
    return 0;
}

LRESULT TrainerWindow::HandleMessage(UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_CREATE:
        Init();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        Paint();
        return 0;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lp);
        RECT rect{0, 0, Scale(MinimumClientWidth), Scale(MinimumClientHeight)};
        AdjustWindowRectExForDpi(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi_);
        limits->ptMinTrackSize = {rect.right - rect.left, rect.bottom - rect.top};
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor)) {
            limits->ptMinTrackSize.x = std::min(limits->ptMinTrackSize.x, monitor.rcWork.right - monitor.rcWork.left);
            limits->ptMinTrackSize.y = std::min(limits->ptMinTrackSize.y, monitor.rcWork.bottom - monitor.rcWork.top);
        }
        return 0;
    }
    case WM_DPICHANGED: {
        dpi_ = HIWORD(wp);
        SetFonts();
        auto rect = *reinterpret_cast<const RECT*>(lp);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (!IsZoomed(hwnd_) && !IsIconic(hwnd_)
            && GetMonitorInfoW(MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST), &monitor)) {
            const auto& work = monitor.rcWork;
            const auto width = std::min(rect.right - rect.left, work.right - work.left);
            const auto height = std::min(rect.bottom - rect.top, work.bottom - work.top);
            rect.left = std::clamp(rect.left, work.left, work.right - width);
            rect.top = std::clamp(rect.top, work.top, work.bottom - height);
            rect.right = rect.left + width;
            rect.bottom = rect.top + height;
        }
        SetWindowPos(hwnd_, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
            SWP_NOZORDER | SWP_NOACTIVATE);
        // PMv2 controls finish their own scaling after the parent handles this message.
        PostMessageW(hwnd_, LayoutAfterDpiMessage, 0, 0);
        return 0;
    }
    case LayoutAfterDpiMessage:
        if (!IsIconic(hwnd_)) Layout();
        return 0;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        return ColorControl(message, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
    case WM_DRAWITEM:
        return DrawButton(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    case WM_NOTIFY:
        return Notify(*reinterpret_cast<const NMHDR*>(lp));
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        if (IsEditor(GetFocus())) SetFocus(hwnd_);
        break;
    case WM_MOUSEWHEEL:
        if (page_ < ItemPage) Scroll(pages_[page_], -1, GET_WHEEL_DELTA_WPARAM(wp));
        return 0;
    case WM_CONTEXTMENU: {
        int action = GetDlgCtrlID(reinterpret_cast<HWND>(wp)) - InlineHotkeyButton;
        if (action >= 0 && action < dsr::HotkeyActionCount) {
            EditHotkeyMenu(action, lp);
            return 0;
        }
        break;
    }
    case WM_ACTIVATEAPP:
        if (!wp) {
            editorReturnHeld_ = false;
            EndHotkeyCapture();
        } else if (globalHotkeys_ && IsEditor(GetFocus())) {
            ReleaseHotkeys();
        }
        PostMessageW(hwnd_, SyncHotkeysMessage, 0, 0);
        break;
    case WM_COMMAND: {
        int id = LOWORD(wp), event = HIWORD(wp);
        int action = id - InlineHotkeyButton;
        if (id == SearchEdit && event == EN_CHANGE) {
            QueueSearch();
            return 0;
        }
        if (lp && event == EN_CHANGE && composingEdit_ != reinterpret_cast<HWND>(lp))
            ClampAttributeInput(reinterpret_cast<HWND>(lp));
        if (lp && event == BN_CLICKED) {
            if (id == ConnectButton) ToggleConnection();
            else if (id == HotkeysButton) ToggleHotkeys();
            else if (id == LanguageButton) ToggleLanguage();
            else if (id == GitHubStarButton) {
                const auto opened = ShellExecuteW(hwnd_, L"open", GitHubUrl, nullptr, nullptr, SW_SHOWNORMAL);
                if (reinterpret_cast<INT_PTR>(opened) <= 32)
                    ShowFeedback(T(L"无法打开 GitHub 仓库链接。", L"Could not open the GitHub repository."), Red);
            }
            else if (id >= TabButton && id < TabButton + PageCount) SelectPage(id - TabButton);
            else if (id >= FeatureButton && id < FeatureButton + static_cast<int>(rows_.size()))
                UseFeature(rows_[id - FeatureButton]);
            else if (action >= 0 && action < dsr::HotkeyActionCount) BeginHotkeyCapture(action);
            else if (id == CategoryButton) SelectCategory();
            else if (id == GrantButton) GrantItem();
            else if (id == CollectionGroupButton) SelectCollectionGroup();
            else if (id == CollectionMissingButton) {
                collectionMissingOnly_ = !collectionMissingOnly_;
                RenderCollection();
            }
        } else if (lp && event == BN_KILLFOCUS && action >= 0 && action == capturingHotkey_) {
            EndHotkeyCapture();
        } else if (lp && event == EN_KILLFOCUS && IsEditor(reinterpret_cast<HWND>(lp))) {
            const auto editor = reinterpret_cast<HWND>(lp);
            if (editor == quantity_.edit) {
                quantity_.Value(true);
            } else if (editor != search_) {
                const auto row = std::ranges::find(rows_, editor, [](const FeatureRow& entry) { return entry.input.edit; });
                if (row != rows_.end()) row->input.Value(true);
            }
            PostMessageW(hwnd_, SyncHotkeysMessage, 0, 0);
            return 0;
        } else if (lp && (event == BN_SETFOCUS || event == EN_SETFOCUS)) {
            HWND control = reinterpret_cast<HWND>(lp);
            for (const auto& row : rows_)
                if (control == row.button || control == row.input.edit
                    || control == hotkeyButtons_[static_cast<size_t>(row.feature->id)]) Reveal(row);
            if (event == EN_SETFOCUS && IsEditor(control)) {
                if (globalHotkeys_) ReleaseHotkeys();
                return 0;
            }
        }
        if (!commandActive_) SyncHotkeys();
        return 0;
    }
    case SyncHotkeysMessage:
        SyncHotkeys();
        return 0;
    case CommitNumberMessage:
        CommitNumber(reinterpret_cast<HWND>(lp));
        SyncHotkeys();
        return 0;
    case WM_HOTKEY:
        if (wp >= HotkeyBase && wp < HotkeyBase + dsr::HotkeyActionCount) {
            const int action = static_cast<int>(wp - HotkeyBase);
            constexpr UINT modifiers = MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN;
            if (registeredHotkeys_[action]) UseHotkey(action, {LOWORD(lp) & modifiers, HIWORD(lp)});
        }
        return 0;
    case WM_INPUT: {
        const auto chord = ReadRawHotkey(reinterpret_cast<HRAWINPUT>(lp));
        const LRESULT result = DefWindowProcW(hwnd_, message, wp, lp);
        if (chord) {
            const auto binding = std::ranges::find(hotkeys_.bindings, *chord);
            if (binding != hotkeys_.bindings.end())
                UseHotkey(static_cast<int>(binding - hotkeys_.bindings.begin()), *chord);
        }
        return result;
    }
    case WM_TIMER:
        if (wp == SessionTimer) {
            Refresh();
            SyncHotkeys();
        }
        else if (wp == CatalogTimer) {
            FinishCatalog();
            RefreshCollection();
        }
        else if (wp == SearchTimer) {
            try {
                PollSearch();
            } catch (...) {
                KillTimer(hwnd_, SearchTimer);
                throw;
            }
        }
        return 0;
    case WM_CLOSE: {
        if (commandActive_) return 0;
        const ScopedOperation command(commandActive_);
        ReleaseHotkeys();
        if (session_ && session_->IsRunning()) {
            try {
                session_->DisableFeatures();
            } catch (const std::exception& e) {
                auto question = dsr::UiError(e.what(), language_) + T(L"\n仍然关闭修改器？", L"\nClose the trainer anyway?");
                if (Dialog(question, T(L"关闭修改器", L"Close Trainer"), MB_YESNO | MB_ICONWARNING
                    | MB_DEFBUTTON2) != IDYES) return 0;
            }
        }
        DestroyWindow(hwnd_);
        return 0;
    }
    case WM_DESTROY:
        ReleaseHotkeys();
        KillTimer(hwnd_, SessionTimer);
        KillTimer(hwnd_, CatalogTimer);
        KillTimer(hwnd_, SearchTimer);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd_, message, wp, lp);
}

LRESULT CALLBACK TrainerWindow::LanguageButtonProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
    UINT_PTR subclass, DWORD_PTR)
{
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(hwnd, LanguageButtonProc, subclass);
    // Owner-drawn buttons otherwise report a double-click instead of a second press.
    if (message == WM_LBUTTONDBLCLK) message = WM_LBUTTONDOWN;
    return DefSubclassProc(hwnd, message, wp, lp);
}

LRESULT CALLBACK TrainerWindow::EditProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
    UINT_PTR, DWORD_PTR context)
{
    auto& app = *reinterpret_cast<TrainerWindow*>(context);
    if (message == WM_IME_STARTCOMPOSITION) {
        app.composingEdit_ = hwnd;
        if (hwnd == app.search_) app.QueueSearch();
    }
    const auto result = DefSubclassProc(hwnd, message, wp, lp);
    if ((message == WM_IME_ENDCOMPOSITION || message == WM_KILLFOCUS) && app.composingEdit_ == hwnd) {
        app.composingEdit_ = nullptr;
        if (hwnd == app.search_) app.QueueSearch(true);
        else app.ClampAttributeInput(hwnd);
    }
    return result;
}

LRESULT CALLBACK TrainerWindow::MainProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    auto* app = reinterpret_cast<TrainerWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<const CREATESTRUCTW*>(lp);
        app = static_cast<TrainerWindow*>(create->lpCreateParams);
        app->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app)
        return DefWindowProcW(hwnd, message, wp, lp);
    try {
        return app->HandleMessage(message, wp, lp);
    } catch (const std::exception& e) {
        auto error = dsr::UiError(e.what(), app->language_);
        if (message == WM_CREATE) {
            app->Dialog(error, WindowTitle.In(app->language_), MB_OK | MB_ICONERROR);
            return -1;
        }
        if (app->feedback_) app->ShowFeedback(std::move(error), Red);
        return 0;
    }
}

LRESULT CALLBACK TrainerWindow::PageProc(HWND panel, UINT message, WPARAM wp, LPARAM lp)
{
    HWND main = GetParent(panel);
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(panel, &paint);
        Fill(dc, paint.rcPaint, Surface);
        EndPaint(panel, &paint);
        return 0;
    }
    case WM_VSCROLL: {
        auto* app = reinterpret_cast<TrainerWindow*>(GetWindowLongPtrW(main, GWLP_USERDATA));
        if (app && !lp) app->Scroll(panel, LOWORD(wp));
        return 0;
    }
    case WM_DRAWITEM:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_COMMAND:
    case WM_NOTIFY:
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MOUSEWHEEL:
    case WM_CONTEXTMENU:
        return SendMessageW(main, message, wp, lp);
    }
    return DefWindowProcW(panel, message, wp, lp);
}

int TrainerWindow::Run(int show)
{
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_UPDOWN_CLASS};
    if (!InitCommonControlsEx(&controls))
        throw std::runtime_error("无法初始化 Windows 界面控件。");

    WNDCLASSEXW panel{};
    panel.cbSize = sizeof(panel);
    panel.hInstance = module_;
    panel.lpfnWndProc = PageProc;
    panel.lpszClassName = PanelClass;
    panel.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassExW(&panel))
        throw std::runtime_error("无法注册修改器页面。");

    WNDCLASSEXW cls{};
    cls.cbSize = sizeof(cls);
    cls.hInstance = module_;
    cls.lpfnWndProc = MainProc;
    cls.lpszClassName = WindowClass;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hIcon = LoadIconW(module_, MAKEINTRESOURCEW(AppIcon));
    cls.hIconSm = static_cast<HICON>(LoadImageW(module_, MAKEINTRESOURCEW(AppIcon), IMAGE_ICON, 16, 16, LR_SHARED));
    if (!RegisterClassExW(&cls))
        throw std::runtime_error("无法注册修改器窗口。");

    POINT cursor{};
    GetCursorPos(&cursor);
    auto monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo))
        throw std::runtime_error("无法读取窗口所在的显示器。");
    const RECT& work = monitorInfo.rcWork;
    constexpr DWORD extended = WS_EX_CONTROLPARENT;
    constexpr DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    HWND window = CreateWindowExW(extended, WindowClass, WindowTitle.In(language_), style, work.left, work.top,
        Scale(760), Scale(688), nullptr, nullptr, module_, this);
    if (!window)
        return 1;
    RECT frame{0, 0, Scale(760), Scale(688)};
    AdjustWindowRectExForDpi(&frame, style, FALSE, extended, dpi_);
    int width = std::min(frame.right - frame.left, work.right - work.left);
    int height = std::min(frame.bottom - frame.top, work.bottom - work.top);
    SetWindowPos(window, nullptr, work.left + (work.right - work.left - width) / 2,
        work.top + (work.bottom - work.top - height) / 2, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    BOOL dark = TRUE;
    if (FAILED(DwmSetWindowAttribute(window, 20, &dark, sizeof(dark))))
        DwmSetWindowAttribute(window, 19, &dark, sizeof(dark));
    ShowWindow(window, show);
    UpdateWindow(window);
    Refresh();
    SyncHotkeys();
    MSG message{};
    BOOL next = 0;
    while ((next = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (CaptureHotkeyInput(message) || HandleEditorReturn(message)) continue;
        if (message.message == WM_HOTKEY || message.message == WM_INPUT || !IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return next < 0 ? 1 : static_cast<int>(message.wParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE module, HINSTANCE, PWSTR, int show)
{
    const auto language = dsr::LoadUiLanguage();
    try {
        return TrainerWindow(module, language).Run(show);
    } catch (const std::exception& e) {
        auto error = dsr::UiError(e.what(), language);
        MessageBoxExW(nullptr, error.c_str(), WindowTitle.In(language), MB_OK | MB_ICONERROR,
            DialogLanguage(language));
        return 1;
    }
}
