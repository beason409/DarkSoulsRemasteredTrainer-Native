#include "FeatureState.hpp"

#include <algorithm>
#include <bit>
#include <exception>
#include <stdexcept>

namespace dsr {
namespace {

constexpr Address CharacterFlags = 0x524;
constexpr Address NoMagicConsumption = 0x1C77E5E;
constexpr Address PlayerExterminate = 0x1C77E5A;
constexpr std::uint32_t FullByte = 0xFF;
constexpr std::array invincibilityComponents{
    TrainerFeature::TerrainImmunity, TrainerFeature::StatusImmunity,
    TrainerFeature::InfiniteHealth, TrainerFeature::InfiniteStamina,
};

bool NeedsActorForRestoration(TrainerFeature feature) {
    using enum TrainerFeature;
    switch (feature) {
        case InfiniteHealth:
        case InfiniteStamina:
        case InfiniteItems:
        case MoveSpeed: return true;
        default: return false;
    }
}

int CharacterValueOffset(TrainerFeature feature) {
    using enum TrainerFeature;
    switch (feature) {
        case SetHumanity: return 0x84;
        case SetLevel: return 0x90;
        case SetVitality: return 0x40;
        case SetAttunement: return 0x48;
        case SetEndurance: return 0x50;
        case SetStrength: return 0x58;
        case SetDexterity: return 0x60;
        case SetResistance: return 0x88;
        case SetIntelligence: return 0x68;
        case SetFaith: return 0x70;
        default: return 0;
    }
}

void WriteOverrideValue(HANDLE writer, Address address, std::uint32_t value, bool isByte) {
    if (isByte)
        ProcessMemory::WriteByte(writer, address, static_cast<std::uint8_t>(value));
    else
        ProcessMemory::WriteInt32(writer, address, std::bit_cast<int>(value));
}

}  // namespace

bool GameSession::SupportsFeature(TrainerFeature feature) {
    return feature >= TrainerFeature::InfiniteHealth && static_cast<std::size_t>(feature) < Features.size();
}

bool GameSession::HasActiveFeatures() const {
    return features_ && !features_->active.empty();
}

bool GameSession::HasSuspendedFeatures() const {
    return features_ && !features_->suspended.empty();
}

bool GameSession::HasPendingOfflineRestoration() const {
    return features_ && std::ranges::any_of(features_->active, [](const auto& entry) {
        return entry.second.restoreAfterOfflineLoss;
    });
}

bool GameSession::IsFeatureActive(TrainerFeature feature) const {
    if (!features_) return false;
    const auto entry = features_->active.find(feature);
    return entry != features_->active.end() && entry->second.requested;
}

bool GameSession::IsFeatureSuspended(TrainerFeature feature) const {
    return features_ && features_->suspended.contains(feature);
}

void GameSession::CancelSuspendedFeature(TrainerFeature feature) {
    if (features_) features_->suspended.erase(feature);
}

void GameSession::SetFeature(TrainerFeature feature, const PlayerState& expected, int value, bool enabled) {
    const auto& info = GetFeature(feature);
    if (!SupportsFeature(feature))
        throw std::runtime_error("此功能正在适配当前版本。");
    if (enabled && IsCharacterAttribute(feature))
        value = std::min(value, info.max);
    if (enabled && (value < info.min || value > info.max))
        throw std::out_of_range("数值超出此功能的支持范围。");
    if (feature == TrainerFeature::SetSouls) {
        SetSouls(value, expected);
        return;
    }
    if (!enabled) CancelSuspendedFeature(feature);
    if (!enabled && !IsFeatureActive(feature))
        return;

    auto writer = memory_.OpenWriter();
    auto current = RequirePlayer(expected, enabled);
    if (!features_)
        features_ = std::make_shared<FeatureState>();

    using enum TrainerFeature;
    auto& active = features_->active;
    const auto restoring = [&active](TrainerFeature target) {
        const auto entry = active.find(target);
        return entry != active.end() && entry->second.restoreAfterOfflineLoss;
    };
    if (enabled && (restoring(feature) || (feature == NoHit
        && std::ranges::any_of(invincibilityComponents, restoring))))
        throw std::runtime_error("该功能仍在等待恢复，请等恢复完成后再启用。");

    auto currentActivation = [&](TrainerFeature component) -> FeatureState::ActiveFeature* {
        auto entry = active.find(component);
        return entry != active.end() && SamePlayer(entry->second.owner, current) ? &entry->second : nullptr;
    };
    const auto* invincible = currentActivation(NoHit);
    if (feature == NoHit && enabled) {
        const bool alreadyInvincible = invincible && !invincible->pendingRestore;
        std::array<TrainerFeature, invincibilityComponents.size()> acquired{};
        std::size_t count = 0;
        try {
            for (const auto component : invincibilityComponents) {
                const auto* prior = currentActivation(component);
                if (prior && !prior->pendingRestore) continue;
                if (!prior || !prior->requested) acquired[count++] = component;
                ApplyFeature(component, current, writer.get(), 0, true, prior && prior->requested);
            }
            ApplyFeature(NoHit, current, writer.get(), value, true, true);
        } catch (...) {
            const auto failure = std::current_exception();
            if (!alreadyInvincible) {
                try { ApplyFeature(NoHit, current, writer.get(), 0, false, false); }
                catch (...) { /* Keep ownership for the next disable attempt. */ }
            }
            while (count > 0) {
                const auto component = acquired[--count];
                try { ApplyFeature(component, current, writer.get(), 0, false, false); }
                catch (...) {
                    if (auto* entry = currentActivation(component)) entry->pendingRestore = true;
                    active.try_emplace(NoHit, FeatureState::ActiveFeature{current, value, true});
                }
            }
            std::rethrow_exception(failure);
        }
        return;
    }
    if (feature == NoHit) {
        std::exception_ptr firstError;
        for (const auto component : invincibilityComponents) {
            const auto prior = active.find(component);
            if (prior == active.end() || prior->second.requested) continue;
            try { ApplyFeature(component, current, writer.get(), 0, false, false); }
            catch (...) { if (!firstError) firstError = std::current_exception(); }
        }
        if (firstError) std::rethrow_exception(firstError);
    } else if (invincible && !invincible->pendingRestore
        && std::ranges::find(invincibilityComponents, feature) != invincibilityComponents.end()) {
        if (auto* entry = currentActivation(feature); entry && !entry->pendingRestore) {
            entry->requested = enabled;
            return;
        }
    }
    ApplyFeature(feature, current, writer.get(), value, enabled, true);
}

void GameSession::ApplyFeature(TrainerFeature feature, const PlayerState& current, HANDLE writer, int value,
    bool enabled, bool requested) {
    auto& features = *features_;
    auto prior = features.active.find(feature);
    if (!enabled && prior == features.active.end()) return;
    if (prior != features.active.end() && !SamePlayer(prior->second.owner, current)) {
        FeatureState::Operation(features, *this, writer, feature).RestoreDetached();
        features.Forget(feature);
        if (!enabled)
            return;
        prior = features.active.end();
    }

    FeatureState::Operation operation(features, *this, writer, feature);
    const bool continuous = GetFeature(feature).IsContinuous();
    try {
        operation.Run(current, enabled ? value : prior->second.value, enabled);
    } catch (const std::exception&) {
        if (prior == features.active.end() && continuous && enabled
            && (!operation.ledger.empty() || operation.OwnsResonanceEffect()
                || (feature == TrainerFeature::NoHit && features.hitProtection.code)
                || (feature == TrainerFeature::InfiniteItems && features.inventoryUseProtected)
                || (feature == TrainerFeature::GameSpeed && features.gamePacerClock.cell)
                || (feature == TrainerFeature::TerrainImmunity && features.lavaProtection.code)
                || (feature == TrainerFeature::MoveSpeed && features.movementGuard.code)
                || (feature == TrainerFeature::MaxItemDiscovery && features.lootAward.code)))
            features.active.insert_or_assign(feature, FeatureState::ActiveFeature{current, value, true, requested});
        throw;
    }

    if (!enabled)
        features.Forget(feature);
    else if (continuous)
        features.active.insert_or_assign(feature, FeatureState::ActiveFeature{current, value, false, requested});
}

void GameSession::MaintainFeatures(const SessionState& state) {
    MaintainFeatures(state, true);
}

void GameSession::RefreshFeatures(std::optional<SessionState>& snapshot) {
    try {
        snapshot = ReadState();
    } catch (...) {
        snapshot.reset();
        MaintainFeatures(SessionState{});
        throw;
    }
    MaintainFeatures(*snapshot, false);
}

void GameSession::MaintainFeatures(const SessionState& state, bool refreshState) {
    if (!HasActiveFeatures() && !HasSuspendedFeatures())
        return;
    if (state.mode != SessionMode::Offline) {
        SuspendFeatures(!state.onlineConfirmed);
        return;
    }

    std::exception_ptr firstError;
    const bool restoring = HasPendingOfflineRestoration();
    if (restoring) {
        try { RestoreFeaturesAfterOfflineLoss(false); }
        catch (...) { firstError = std::current_exception(); }
    }
    if (!HasActiveFeatures() && !HasSuspendedFeatures()) {
        if (firstError) std::rethrow_exception(firstError);
        return;
    }

    // Caller-supplied snapshots may be stale. Restoration can also make this
    // call's own snapshot stale before it starts maintaining active features.
    SessionState live;
    try { live = refreshState || restoring ? ReadState() : state; }
    catch (...) {
        SuspendFeatures(true);
        throw;
    }
    if (live.mode != SessionMode::Offline) {
        SuspendFeatures(!live.onlineConfirmed);
        return;
    }

    auto& features = *features_;
    if (live.player && std::ranges::any_of(features.active, [&live](const auto& entry) {
        const auto& setting = entry.second;
        return !setting.restoreAfterOfflineLoss && !SamePlayer(setting.owner, *live.player);
    }))
        SuspendFeatures(true);

    UniqueHandle writer;
    for (auto iter = features.active.begin(); iter != features.active.end();) {
        const auto& [feature, setting] = *iter++;
        if (setting.restoreAfterOfflineLoss)
            continue;
        try {
            if (!writer) writer = memory_.OpenWriter();
            FeatureState::Operation operation(features, *this, writer.get(), feature);
            if (!live.player) {
                Address movementPlayer = 0;
                if (feature == TrainerFeature::MoveSpeed) {
                    const Address world = memory_.ReadPointer(image_ + Build::WorldManager);
                    const Address data = memory_.ReadPointer(image_ + Build::DataManager);
                    if (memory_.ReadPointer(world + Build::Player) == setting.owner.player
                        && memory_.ReadPointer(data + Build::PlayerData) == setting.owner.playerData)
                        movementPlayer = setting.owner.player;
                }
                operation.RestoreDetached(movementPlayer, true);
            } else if (state.player && SamePlayer(*state.player, *live.player)
                && live.player->health > 0 && !setting.pendingRestore) {
                operation.Run(*live.player, setting.value, true);
            }
        } catch (const std::exception&) {
            if (!firstError)
                firstError = std::current_exception();
        }
    }
    if (live.CanWrite() && state.player && SamePlayer(*state.player, *live.player) && !HasPendingOfflineRestoration()) {
        try { ResumeSuspendedFeatures(*live.player); }
        catch (...) { if (!firstError) firstError = std::current_exception(); }
    }
    if (firstError)
        std::rethrow_exception(firstError);
}

void GameSession::DisableFeatures() {
    if (features_) features_->suspended.clear();
    if (!HasActiveFeatures() || !IsRunning())
        return;

    SessionState state;
    try { state = ReadState(); }
    catch (...) {
        RestoreFeaturesAfterOfflineLoss(true);
        if (!HasActiveFeatures()) return;
        throw;
    }
    if (state.mode != SessionMode::Offline || !state.player) {
        RestoreFeaturesAfterOfflineLoss(true);
        if (!HasActiveFeatures()) return;
        throw std::runtime_error("需要载入原离线角色才能关闭已启用的功能。退出游戏可清除本次会话的运行时修改。");
    }

    std::exception_ptr firstError;
    try { RestoreFeaturesAfterOfflineLoss(false); }
    catch (...) { firstError = std::current_exception(); }

    UniqueHandle writer;
    PlayerState current;
    for (auto iter = features_->active.begin(); iter != features_->active.end();) {
        const auto& [feature, setting] = *iter++;
        if (setting.restoreAfterOfflineLoss)
            continue;
        try {
            if (!writer) {
                auto handle = memory_.OpenWriter();
                current = RequirePlayer(*state.player, false);
                writer = std::move(handle);
            }
            ApplyFeature(feature, current, writer.get(), 0, false, false);
        } catch (const std::exception&) {
            if (!firstError)
                firstError = std::current_exception();
        }
    }
    if (firstError)
        std::rethrow_exception(firstError);
    if (HasActiveFeatures())
        throw std::runtime_error("部分功能仍在等待恢复，请保持游戏和修改器开启，或退出游戏清除剩余运行时修改。");
}

void GameSession::SuspendFeatures(bool keepSelections) {
    if (!features_) return;
    if (keepSelections) {
        for (const auto& [feature, setting] : features_->active) {
            if (setting.requested && !setting.pendingRestore && !setting.restoreAfterOfflineLoss)
                features_->suspended.insert_or_assign(feature, setting.value);
        }
    } else {
        features_->suspended.clear();
    }
    RestoreFeaturesAfterOfflineLoss(true);
}

void GameSession::ResumeSuspendedFeatures(const PlayerState& player) {
    auto& suspended = features_->suspended;
    std::exception_ptr firstError;
    for (auto iter = suspended.begin(); iter != suspended.end();) {
        const auto request = iter++;
        try {
            SetFeature(request->first, player, request->second, true);
            suspended.erase(request);
        } catch (const std::exception&) {
            if (!firstError) firstError = std::current_exception();
            // Restore any partial enable before retrying with a fresh player snapshot.
            for (auto& [feature, setting] : features_->active) {
                if (!setting.pendingRestore) continue;
                setting.requested = false;
                setting.restoreAfterOfflineLoss = true;
            }
            if (HasPendingOfflineRestoration()) {
                try { RestoreFeaturesAfterOfflineLoss(false); }
                catch (...) { /* The next refresh retries restoration. */ }
                break;
            }
        }
    }
    if (firstError) std::rethrow_exception(firstError);
}

void GameSession::RestoreFeaturesAfterOfflineLoss(bool closeAll) {
    if (!HasActiveFeatures() || !IsRunning()) return;
    auto& features = *features_;
    if (closeAll) {
        for (auto& [feature, setting] : features.active) {
            setting.restoreAfterOfflineLoss = true;
            setting.pendingRestore = true;
            setting.requested = false;
        }
    } else if (!HasPendingOfflineRestoration()) {
        return;
    }

    auto writer = memory_.OpenWriter();
    std::exception_ptr firstError;

    for (auto iter = features.active.begin(); iter != features.active.end();) {
        const auto& [feature, setting] = *iter++;
        if (!setting.restoreAfterOfflineLoss)
            continue;

        std::optional<PlayerState> current;
        if (NeedsActorForRestoration(feature)) {
            try { current = ReadPlayer(memory_.ReadPointer(image_ + Build::DataManager)); }
            catch (...) { if (!firstError) firstError = std::current_exception(); }
        }
        try {
            FeatureState::Operation operation(features, *this, writer.get(), feature);
            const bool complete = current && SamePlayer(setting.owner, *current)
                ? operation.RestoreOwnedActor(*current)
                : operation.RestoreDetached(0, !current);
            if (complete) features.Forget(feature);
        } catch (const std::exception&) {
            if (!firstError) firstError = std::current_exception();
        }
    }
    if (firstError) std::rethrow_exception(firstError);
}

void FeatureState::Forget(TrainerFeature feature) {
    active.erase(feature);
    overrides.erase(feature);
}

FeatureState::Operation::Operation(FeatureState& state_, GameSession& session_, HANDLE writer_, TrainerFeature feature_)
    : state(state_), session(session_), memory(session_.memory_), image(session_.image_), writer(writer_),
      feature(feature_), ledger(state_.overrides[feature_]) {}

void FeatureState::Operation::Run(const PlayerState& player, int value, bool enabled) {
    using enum TrainerFeature;
    const auto flags = player.player + CharacterFlags;
    switch (feature) {
        case InfiniteHealth:
            Override(flags, 0x40, 0x40, enabled);
            if (enabled && player.health < player.maxHealth)
                ProcessMemory::WriteInt32(writer, player.player + Build::Health, player.maxHealth);
            return;
        case InfiniteStamina:
            Override(flags, 0x400, 0x400, enabled);
            if (enabled && player.stamina < player.maxStamina)
                ProcessMemory::WriteInt32(writer, player.player + Build::Stamina, player.maxStamina);
            return;
        case InfiniteMagic: Override(image + NoMagicConsumption, 1, FullByte, enabled, true); return;
        case InfiniteItems:
            if (enabled) {
                const bool wasProtected = state.inventoryUseProtected;
                try {
                    ApplyInventoryUseProtection(true);
                    Override(flags, 0x0100'0000, 0x0100'0000, true);
                } catch (...) {
                    if (!wasProtected) {
                        try { ApplyInventoryUseProtection(false); }
                        catch (...) { /* Retry restoration through the feature state. */ }
                    }
                    throw;
                }
            } else {
                ApplyInventoryUseProtection(false);
                Override(flags, 0, 0x0100'0000, false);
            }
            return;
        case NoHit:
            ApplyHitRejection(enabled);
            return;
        case OneHitKill: Override(image + PlayerExterminate, 1, FullByte, enabled, true); return;
        case PoisonImmunity:
        case BleedImmunity:
        case CurseImmunity:
        case StatusImmunity:
        case PlayerDamageMultiplier:
            ApplyResonanceEffect(player.player, value, enabled);
            return;
        case MaxItemDiscovery: ApplyMaxItemDiscovery(enabled); return;
        case TerrainImmunity: ApplyTerrainImmunity(enabled); return;
        case GameSpeed: ApplyGameSpeed(value, enabled); return;
        case ZeroWeight: ApplyZeroWeight(enabled); return;
        case InfiniteDurability: MaintainEquipmentDurability(player, enabled); return;
        case MoveSpeed: ApplyMovement(player, value, enabled); return;
        default: break;
    }

    const int offset = CharacterValueOffset(feature);
    if (offset == 0)
        throw std::runtime_error("当前功能暂无法执行。");

    const Address address = player.playerData + offset;
    int previous = 0;
    if (!memory.TryReadInt32(address, previous))
        throw std::runtime_error("暂时无法读取当前角色属性。");
    if (previous == value)
        return;
    ProcessMemory::WriteInt32(writer, address, value);
    const auto updatedPlayer = session.ReadState().player;
    int updated = 0;
    if (!updatedPlayer || !GameSession::SamePlayer(*updatedPlayer, player)
        || !memory.TryReadInt32(address, updated) || updated != value)
        throw std::runtime_error("已提交属性修改，请核对当前角色数值。");
}

bool FeatureState::Operation::RestoreOwnedActor(const PlayerState& player) {
    if (feature == TrainerFeature::MoveSpeed)
        return RestoreMovementOverrides(player.player, true);
    Run(player, 0, false);
    return true;
}

bool FeatureState::Operation::RestoreDetached(Address movementPlayer, bool holdActor) {
    if (feature == TrainerFeature::MaxItemDiscovery) {
        ApplyMaxItemDiscovery(false);
        return true;
    }
    for (auto iter = ledger.begin(); iter != ledger.end();) {
        const auto [address, entry] = *iter++;
        if (address >= image && address - image < Build::ImageSize)
            Override(address, 0, entry.mask, false, entry.isByte);
    }

    switch (feature) {
        case TrainerFeature::NoHit: ApplyHitRejection(false); return true;
        case TrainerFeature::InfiniteItems:
            ApplyInventoryUseProtection(false);
            return !holdActor || ledger.empty();
        case TrainerFeature::PoisonImmunity:
        case TrainerFeature::BleedImmunity:
        case TrainerFeature::CurseImmunity:
        case TrainerFeature::StatusImmunity:
        case TrainerFeature::PlayerDamageMultiplier:
            ApplyResonanceEffect(0, 0, false);
            return true;
        case TrainerFeature::TerrainImmunity: ApplyTerrainImmunity(false); return true;
        case TrainerFeature::GameSpeed: ApplyGameSpeed(0, false); return true;
        case TrainerFeature::ZeroWeight: RestoreWeightOverrides(); return true;
        case TrainerFeature::InfiniteDurability:
            state.equippedDurability.clear();
            state.durabilityOwner = 0;
            return true;
        case TrainerFeature::MoveSpeed:
            if (!movementPlayer && holdActor) return ledger.empty();
            return RestoreMovementOverrides(movementPlayer, holdActor);
        default: return !holdActor || ledger.empty();
    }
}

void FeatureState::Operation::Override(Address address, std::uint32_t value, std::uint32_t mask, bool enabled, bool isByte) {
    Override(ledger, address, value, mask, enabled, isByte);
}

void FeatureState::Operation::Override(Ledger& changes, Address address, std::uint32_t value, std::uint32_t mask,
    bool enabled, bool isByte) {
    auto prior = changes.find(address);
    if (!enabled && prior == changes.end())
        return;

    int read = 0;
    const bool canRead = isByte ? (read = memory.ReadByte(address)) >= 0 : memory.TryReadInt32(address, read);
    if (!canRead)
        throw std::runtime_error("暂时无法读取功能对应的游戏数据。");
    const auto current = std::bit_cast<std::uint32_t>(read);

    if (!enabled) {
        const auto& entry = prior->second;
        const auto restored = (current & ~entry.mask) | entry.original;
        if ((current & entry.mask) == entry.lastWritten && restored != current)
            WriteOverrideValue(writer, address, restored, isByte);
        changes.erase(prior);
        return;
    }

    const auto updated = (current & ~mask) | (value & mask);
    if (prior == changes.end() && updated == current)
        return;
    const auto original = prior == changes.end() ? current & mask : prior->second.original;
    changes.insert_or_assign(address, MemoryOverride{original, updated & mask, mask, isByte});
    if (updated != current)
        WriteOverrideValue(writer, address, updated, isByte);
}

}  // namespace dsr
