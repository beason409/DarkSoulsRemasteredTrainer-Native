#pragma once

#include "UiLanguage.hpp"

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace dsr {

using Address = std::uintptr_t;

class UniqueHandle {
public:
    explicit UniqueHandle(HANDLE handle = nullptr) noexcept : handle_(handle) {}
    ~UniqueHandle() { reset(); }
    UniqueHandle(UniqueHandle&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            reset();
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }
    HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ && handle_ != INVALID_HANDLE_VALUE; }

private:
    void reset() noexcept { if (*this) CloseHandle(handle_); }
    HANDLE handle_;
};

namespace Build {
inline constexpr wchar_t ExeName[] = L"DarkSoulsRemastered.exe";
inline constexpr wchar_t SteamBuild[] = L"10943698";
inline constexpr int ImageSize = 0x319B000;
inline constexpr int WorldManager = 0x1C77E50;
inline constexpr int CameraManager = 0x1C7A488;
inline constexpr int DataManager = 0x1C8A530;
inline constexpr int NetworkManager = 0x1C74E08;
inline constexpr int LoginManager = 0x1C8A9A0;
inline constexpr int Player = 0x68;
inline constexpr int FollowCameraTarget = 0x60;
inline constexpr int PlayerData = 0x10;
inline constexpr int NetworkOptions = 0x58;
inline constexpr int LaunchSetting = 0x3F;
inline constexpr int NetworkEnabled = 0xB7D;
inline constexpr int LoggedIn = 0x0A;
inline constexpr int Health = 0x3E8;
inline constexpr int MaxHealth = 0x3EC;
inline constexpr int Stamina = 0x3F8;
inline constexpr int MaxStamina = 0x3FC;
inline constexpr int Souls = 0x94;
}

enum class SessionMode { Unknown, Offline, Online };
struct PlayerState {
    int health{}, maxHealth{}, stamina{}, maxStamina{}, souls{};
    Address player{}, playerData{};
};
struct SessionState {
    SessionMode mode = SessionMode::Unknown;
    std::optional<PlayerState> player;
    bool onlineConfirmed = false;
    bool CanWrite() const { return mode == SessionMode::Offline && player && player->health > 0; }
};

enum class ItemCategory : int { Weapon = 0, Armor = 0x10000000, Accessory = 0x20000000, Goods = 0x40000000 };
struct InventoryItem {
    ItemCategory category{};
    int id{}, quantity{};
};
struct GameItem {
    ItemCategory category{};
    int id{};
    std::wstring name;
    int maxQuantity = 1;
    bool isInternal = false;
    std::wstring englishName;
    bool isSpell = false;
    bool isKeyItem = false;
};
struct ItemGrantResult {
    GameItem item;
    int requested{}, added{}, quantityAfter{};
    int accepted{};
};
std::vector<GameItem> LoadItemCatalog(const std::filesystem::path& exePath);
std::shared_ptr<const std::vector<GameItem>> LoadSharedItemCatalog(const std::filesystem::path& exePath);
std::filesystem::path FindInstalledExe();
bool IsSupportedExe(const std::filesystem::path& path);

enum class TrainerFeature {
    InfiniteHealth, InfiniteMagic, InfiniteStamina, SetHumanity, InfiniteItems, MaxItemDiscovery,
    PoisonImmunity, BleedImmunity, CurseImmunity, OneHitKill, SetSouls, GameSpeed, ZeroWeight, InfiniteDurability,
    SetLevel, SetVitality, SetAttunement, SetEndurance, SetStrength, SetDexterity, SetResistance, SetIntelligence, SetFaith,
    NoHit, MoveSpeed, TerrainImmunity, PlayerDamageMultiplier, StatusImmunity,
};
constexpr bool IsCharacterAttribute(TrainerFeature feature) {
    return feature >= TrainerFeature::SetLevel && feature <= TrainerFeature::SetFaith;
}
enum class FeatureControl { Toggle, Value, Speed };
struct FeatureInfo {
    TrainerFeature id;
    const wchar_t* name;
    const wchar_t* englishName;
    FeatureControl control;
    int min = 0;
    int max = 0;
    constexpr const wchar_t* Name(UiLanguage language) const { return Tr(language, name, englishName); }
    constexpr bool IsContinuous() const { return control != FeatureControl::Value; }
};
inline constexpr int MaxSouls = 999'999'999;
inline constexpr std::array Features{
    FeatureInfo{TrainerFeature::InfiniteHealth, L"无限生命", L"Infinite Health", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::InfiniteMagic, L"无限魔法使用次数", L"Infinite Spell Uses", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::InfiniteStamina, L"无限精力", L"Infinite Stamina", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::SetHumanity, L"编辑人性", L"Set Humanity", FeatureControl::Value, 0, 99},
    FeatureInfo{TrainerFeature::InfiniteItems, L"无限物品使用次数", L"Infinite Item Uses", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::MaxItemDiscovery, L"100%掉宝率", L"100% Drop Rate", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::PoisonImmunity, L"免疫中毒", L"Poison Immunity", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::BleedImmunity, L"免疫流血", L"Bleed Immunity", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::CurseImmunity, L"免疫诅咒", L"Curse Immunity", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::OneHitKill, L"一击必杀", L"One-Hit Kill", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::SetSouls, L"编辑魂", L"Set Souls", FeatureControl::Value, 0, MaxSouls},
    FeatureInfo{TrainerFeature::GameSpeed, L"设置游戏速度", L"Game Speed", FeatureControl::Speed, 1, 100},
    FeatureInfo{TrainerFeature::ZeroWeight, L"负重清零", L"Zero Equip Load", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::InfiniteDurability, L"无限装备耐久度", L"Infinite Durability", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::SetLevel, L"编辑等级", L"Set Level", FeatureControl::Value, 1, 713},
    FeatureInfo{TrainerFeature::SetVitality, L"编辑体力", L"Set Vitality", FeatureControl::Value, 1, 99},
    FeatureInfo{TrainerFeature::SetAttunement, L"编辑记忆力", L"Set Attunement", FeatureControl::Value, 1, 99},
    FeatureInfo{TrainerFeature::SetEndurance, L"编辑持久力", L"Set Endurance", FeatureControl::Value, 1, 99},
    FeatureInfo{TrainerFeature::SetStrength, L"编辑力气", L"Set Strength", FeatureControl::Value, 1, 99},
    FeatureInfo{TrainerFeature::SetDexterity, L"编辑敏捷", L"Set Dexterity", FeatureControl::Value, 1, 99},
    FeatureInfo{TrainerFeature::SetResistance, L"编辑耐力", L"Set Resistance", FeatureControl::Value, 1, 99},
    FeatureInfo{TrainerFeature::SetIntelligence, L"编辑智力", L"Set Intelligence", FeatureControl::Value, 1, 99},
    FeatureInfo{TrainerFeature::SetFaith, L"编辑信仰", L"Set Faith", FeatureControl::Value, 1, 99},
    FeatureInfo{TrainerFeature::NoHit, L"无敌状态", L"God Mode", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::MoveSpeed, L"角色动作速度", L"Action Speed", FeatureControl::Speed, 5, 200},
    FeatureInfo{TrainerFeature::TerrainImmunity, L"免疫地形影响", L"Ignore Terrain Effects", FeatureControl::Toggle},
    FeatureInfo{TrainerFeature::PlayerDamageMultiplier, L"玩家伤害倍率", L"Player Damage Multiplier", FeatureControl::Speed, 1, 1000},
    FeatureInfo{TrainerFeature::StatusImmunity, L"免疫异常状态", L"Status Ailment Immunity", FeatureControl::Toggle},
};
inline const FeatureInfo& GetFeature(TrainerFeature feature) {
    auto index = static_cast<std::size_t>(feature);
    if (index >= Features.size()) throw std::invalid_argument("无效的修改功能。");
    return Features[index];
}

class ProcessMemory {
public:
    explicit ProcessMemory(DWORD processId);
    bool IsRunning() const;
    DWORD ProcessId() const { return processId_; }
    Address ReadPointer(Address address) const;
    int ReadByte(Address address) const;
    bool TryReadInt32(Address address, int& value) const;
    bool TryReadSingle(Address address, float& value) const;
    bool TryRead(Address address, std::span<std::uint8_t> buffer) const;
    bool CanVerifyNoCoopModule() const;
    UniqueHandle Open(DWORD access) const;
    UniqueHandle OpenWriter() const;
    static void WriteInt32(HANDLE writer, Address address, int value);
    static void WriteByte(HANDLE writer, Address address, std::uint8_t value);
    static void Write(HANDLE writer, Address address, std::span<const std::uint8_t> data);

private:
    DWORD processId_;
    UniqueHandle readHandle_;
};

class GameSession {
public:
    static std::unique_ptr<GameSession> Connect(bool allowMissing = false);
    bool IsRunning() const { return memory_.IsRunning(); }
    DWORD ProcessId() const { return memory_.ProcessId(); }
    const std::filesystem::path& ExecutablePath() const { return executablePath_; }
    SessionState ReadState() const;
    std::optional<std::vector<InventoryItem>> ReadInventory(const PlayerState& expected) const;
    static bool SupportsFeature(TrainerFeature feature);
    bool HasActiveFeatures() const;
    bool HasSuspendedFeatures() const;
    bool HasPendingOfflineRestoration() const;
    bool IsFeatureActive(TrainerFeature feature) const;
    bool IsFeatureSuspended(TrainerFeature feature) const;
    bool IsFeaturePending(TrainerFeature feature) const;
    void CancelSuspendedFeature(TrainerFeature feature);
    void SetFeature(TrainerFeature feature, const PlayerState& expected, int value = 0, bool enabled = true);
    void MaintainFeatures(const SessionState& state);
    void RefreshFeatures(std::optional<SessionState>& snapshot);
    void DisableFeatures();
    ItemGrantResult GrantItem(const GameItem& requested, int quantity, const PlayerState& expected);

private:
    friend struct FeatureState;
    friend struct SessionFixture;
    GameSession(ProcessMemory memory, Address image, std::filesystem::path executablePath);
    std::optional<PlayerState> ReadPlayer(Address data) const;
    PlayerState RequirePlayer(const PlayerState& expected, bool requireAlive = true) const;
    static bool SamePlayer(const PlayerState& left, const PlayerState& right);
    void SetSouls(int souls, const PlayerState& expected);
    void ApplyFeature(TrainerFeature feature, const PlayerState& current, HANDLE writer, int value, bool enabled, bool requested);
    void MaintainFeatures(const SessionState& state, bool refreshState);
    void SuspendFeatures(bool keepSelections);
    void ResumeSuspendedFeatures(const PlayerState&);
    void RestoreFeaturesAfterOfflineLoss(bool closeAll);
    int CountInventoryItem(const GameItem& item, const PlayerState& player) const;
    static int ClampGrantQuantity(const GameItem& item, int requested, int owned);
    void InsertInventoryItem(const GameItem& item, int quantity, const PlayerState& player);

    ProcessMemory memory_;
    Address image_;
    std::filesystem::path executablePath_;
    std::shared_ptr<struct FeatureState> features_;
    std::shared_ptr<const std::vector<GameItem>> itemCatalog_;
    std::atomic_flag grantingItem_ = ATOMIC_FLAG_INIT;
};

}
