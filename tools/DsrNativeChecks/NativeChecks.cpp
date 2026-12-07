#include "NativeFixture.hpp"
#include "CollectionProgress.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>

void RunFeatureChecks(const dsr::SessionFixture& fixture);
void RunHotkeyChecks();

namespace {
using namespace dsr;
using namespace dsr::checks;

template<class Operation>
void ExpectRejection(Operation operation, const char* description) {
    try {
        operation();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(description);
}

void VerifyStateAndEdits(const SessionFixture& fixture) {
    auto& session = *fixture.session;
    Put(fixture.camera, Build::FollowCameraTarget, Address{});
    auto title = session.ReadState();
    Expect(!title.player && !title.CanWrite(), "Title-screen write gate");
    Put(fixture.camera, Build::FollowCameraTarget, fixture.player);
    auto ready = session.ReadState();
    Expect(ready.CanWrite() && ready.player->health == 410 && ready.player->stamina == -10
        && ready.player->souls == 500, "Read offline player and values");
    auto original = *ready.player;
    for (auto [address, offset] : std::array{
        std::pair{fixture.options, Build::LaunchSetting},
        std::pair{fixture.network, Build::NetworkEnabled},
        std::pair{fixture.login, Build::LoggedIn},
    }) {
        Put(address, offset, std::uint8_t{1});
        auto online = session.ReadState();
        Expect(online.mode == SessionMode::Online && !online.CanWrite(), "Online indicator");
        ExpectRejection([&] { session.SetFeature(TrainerFeature::InfiniteHealth, original); }, "Online write rejected");
        Put(address, offset, std::uint8_t{0});
    }
    Put(fixture.image, Build::LoginManager, Address{});
    Expect(session.ReadState().mode == SessionMode::Unknown, "Missing network state");
    ExpectRejection([&] { session.SetFeature(TrainerFeature::SetSouls, original, 1000); }, "Unknown mode write");
    Put(fixture.image, Build::LoginManager, fixture.login);
    Put(fixture.player, Build::Health, 0);
    Expect(!session.ReadState().CanWrite(), "Dead character write gate");
    ExpectRejection([&] { session.SetFeature(TrainerFeature::InfiniteHealth, original); }, "Dead character feature write");
    Put(fixture.player, Build::Health, 410);
    Put(fixture.data, Build::PlayerData, fixture.anotherWallet);
    ExpectRejection([&] { session.SetFeature(TrainerFeature::SetSouls, original, 1000); }, "Stale character write");
    Expect(Get<int>(fixture.anotherWallet, Build::Souls) == 90, "Character swap preserves other wallet");
    Put(fixture.data, Build::PlayerData, fixture.wallet);
    Put(fixture.wallet, Build::Souls, 504);
    ExpectRejection([&] { session.SetFeature(TrainerFeature::SetSouls, original, 1000); }, "Stale balance write");
    Expect(Get<int>(fixture.wallet, Build::Souls) == 504, "Stale balance preserved");
    original = *session.ReadState().player;
    ExpectRejection([&] { session.SetFeature(TrainerFeature::SetSouls, original, -1); }, "Negative souls rejected");
    ExpectRejection([&] { session.SetFeature(TrainerFeature::SetSouls, original, MaxSouls + 1); }, "Soul cap enforced");
    session.SetFeature(TrainerFeature::SetSouls, original, 123456);
    auto changed = *session.ReadState().player;
    Expect(changed.souls == 123456 && changed.health == 410 && changed.stamina == -10, "Update and verify souls only");
    session.SetFeature(TrainerFeature::SetSouls, changed, 0);
    Expect(Get<int>(fixture.wallet, Build::Souls) == 0, "Set zero souls");
    session.SetFeature(TrainerFeature::SetHumanity, original, 99);
    session.SetFeature(TrainerFeature::SetLevel, original, 713);
    session.SetFeature(TrainerFeature::SetStrength, original, 35);
    Expect(Get<int>(fixture.wallet, 0x84) == 99 && Get<int>(fixture.wallet, 0x90) == 713
        && Get<int>(fixture.wallet, 0x58) == 35, "Character attributes target correct fields");
    struct AttributeLimit { TrainerFeature feature; int offset, maximum; };
    constexpr std::array limits{
        AttributeLimit{TrainerFeature::SetLevel, 0x90, 713},
        AttributeLimit{TrainerFeature::SetVitality, 0x40, 99},
        AttributeLimit{TrainerFeature::SetAttunement, 0x48, 99},
        AttributeLimit{TrainerFeature::SetEndurance, 0x50, 99},
        AttributeLimit{TrainerFeature::SetStrength, 0x58, 99},
        AttributeLimit{TrainerFeature::SetDexterity, 0x60, 99},
        AttributeLimit{TrainerFeature::SetResistance, 0x88, 99},
        AttributeLimit{TrainerFeature::SetIntelligence, 0x68, 99},
        AttributeLimit{TrainerFeature::SetFaith, 0x70, 99},
    };
    for (const auto [feature, offset, maximum] : limits) {
        const int previous = Get<int>(fixture.wallet, offset);
        for (const int entered : {maximum + 1, std::numeric_limits<int>::max()}) {
            Put(fixture.wallet, offset, 1);
            session.SetFeature(feature, original, entered);
            Expect(Get<int>(fixture.wallet, offset) == maximum, "Attribute edits above the cap write the correct maximum");
        }
        ExpectRejection([&] { session.SetFeature(feature, original, 0); }, "Attribute edits below the minimum are rejected");
        Expect(Get<int>(fixture.wallet, offset) == maximum, "Rejected attribute edits preserve the current value");
        Put(fixture.wallet, offset, previous);
    }
    Expect(GameSession::SupportsFeature(TrainerFeature::GameSpeed), "Game speed is available");
}

void VerifyGameSpeed(const SessionFixture& fixture) {
    using enum TrainerFeature;
    auto& session = *fixture.session;
    const auto owner = *session.ReadState().player;
    const auto& feature = GetFeature(GameSpeed);
    constexpr Address PacerTargetRate = 0x60;
    constexpr Address PacerMode = 0x64;
    constexpr Address PacerPresentedFrame = 0x680;
    constexpr Address PacerScheduledFrame = 0x690;
    constexpr std::uint64_t initialCounter = 50'000'000;
    constexpr std::uint64_t initialOrigin = initialCounter - NativeCounterFrequency / 10;
    const ProcessMemory memory(GetCurrentProcessId());
    Put(fixture.pacer, PacerTargetRate, std::uint32_t{60});
    Put(fixture.pacer, PacerMode, std::uint32_t{1});
    Put(fixture.pacer, PacerOrigin, initialOrigin);
    Put(fixture.pacer, PacerLatestCounter, initialCounter);
    Put(fixture.pacer, PacerPresentedFrame, std::uint32_t{5});
    Put(fixture.pacer, PacerScheduledFrame, std::uint32_t{7});

    const auto instructions = [&](const PacerRead& read) {
        return Get<decltype(read.stock)>(fixture.image, read.rva);
    };
    const auto nativeTiming = [&] {
        return Get<std::array<std::uint8_t, StockWorldStepLoad.size()>>(fixture.image, WorldStepLoad) == StockWorldStepLoad
            && Get<std::uint32_t>(fixture.image, WorldStepLiteral) == StockWorldStepBits
            && Get<std::uint64_t>(fixture.image, PacerFrequency) == NativeCounterFrequency
            && Get<std::uint32_t>(fixture.pacer, PacerTargetRate) == 60
            && Get<std::uint32_t>(fixture.pacer, PacerMode) == 1
            && Get<std::uint32_t>(fixture.pacer, PacerPresentedFrame) == 5
            && Get<std::uint32_t>(fixture.pacer, PacerScheduledFrame) == 7;
    };
    const auto stock = [&] {
        return nativeTiming() && std::ranges::all_of(PacerReads, [&](const PacerRead& read) {
            return instructions(read) == read.stock;
        });
    };
    const auto clockFrequency = [&] {
        if (stock()) return NativeCounterFrequency;
        Expect(nativeTiming(), "Game speed preserves the fixed world step, native clock frequency and frame indices");
        Address target = 0;
        for (const auto& read : PacerReads) {
            const auto bytes = instructions(read);
            Expect(std::equal(bytes.begin(), bytes.begin() + 3, read.stock.begin()),
                "The pacer keeps the stock integer divisor instruction");
            const auto nextInstruction = static_cast<std::intptr_t>(fixture.image + read.rva + bytes.size());
            const auto displacement = Get<std::int32_t>(fixture.image, read.rva + 3);
            const auto effectiveFrequency = static_cast<Address>(nextInstruction + displacement);
            Expect(effectiveFrequency != fixture.image + PacerFrequency
                && (!target || effectiveFrequency == target)
                && effectiveFrequency % alignof(std::uint64_t) == 0,
                "All four pacing reads share the same private aligned frequency");
            target = effectiveFrequency;
        }
        std::array<std::uint8_t, sizeof(std::uint64_t)> bytes{};
        Expect(memory.TryRead(target, bytes), "The private frequency is readable");
        return std::bit_cast<std::uint64_t>(bytes);
    };
    const auto scaled = [&](int value) {
        return clockFrequency() == NativeCounterFrequency * 10 / value;
    };
    const auto virtualElapsed = [&] {
        const auto raw = Get<std::uint64_t>(fixture.pacer, PacerLatestCounter);
        const auto origin = Get<std::uint64_t>(fixture.pacer, PacerOrigin);
        const auto frequency = clockFrequency();
        Expect(raw >= origin && frequency, "The native pacer counter has a valid epoch");
        return static_cast<double>(raw - origin) / static_cast<double>(frequency);
    };
    const auto expectElapsed = [&](double expected, const char* description) {
        Expect(std::fabs(virtualElapsed() - expected) < 0.000001, description);
    };

    const auto& lastRead = PacerReads.back();
    auto unexpected = lastRead.stock;
    unexpected[3] ^= 0x01;
    Put(fixture.image, lastRead.rva, unexpected);
    ExpectRejection([&] { session.SetFeature(GameSpeed, owner, 25); },
        "Game speed rejects an unfamiliar pacing operand");
    Expect(instructions(lastRead) == unexpected && !session.IsFeatureActive(GameSpeed),
        "A rejected pacing edit retains the original conflicting instruction");
    Put(fixture.image, lastRead.rva, lastRead.stock);
    Expect(stock() && Get<std::uint64_t>(fixture.pacer, PacerOrigin) == initialOrigin,
        "A late pacing signature mismatch leaves the other reads and clock epoch untouched");

    Expect(feature.min == 1 && feature.max == 100, "Game speed supports 0.1 through 10.0");
    ExpectRejection([&] { session.SetFeature(GameSpeed, owner, feature.min - 1); }, "Reject below game speed range");
    ExpectRejection([&] { session.SetFeature(GameSpeed, owner, feature.max + 1); }, "Reject above game speed range");
    session.SetFeature(GameSpeed, owner, 10);
    Expect(stock(), "Selecting normal game speed uses the native timing instruction");
    session.SetFeature(GameSpeed, owner, feature.min);
    Expect(scaled(feature.min), "Lower game speed bound slows the frame pacing clock");
    expectElapsed(0.1, "Enabling slow motion preserves the current time");
    session.SetFeature(GameSpeed, owner, feature.max);
    Expect(scaled(feature.max), "Upper game speed bound accelerates the pacing clock");
    expectElapsed(0.1, "Changing rates preserves the current time");
    Put(fixture.pacer, PacerLatestCounter, initialCounter + NativeCounterFrequency / 4);
    expectElapsed(2.6, "At ten times speed, a quarter of a real second advances 2.5 virtual seconds");
    session.SetFeature(GameSpeed, owner, 10);
    Expect(stock(), "Selecting normal speed while enabled restores all stock pacing operands");
    Expect(Get<std::uint64_t>(fixture.pacer, PacerLatestCounter) == initialCounter + NativeCounterFrequency / 4,
        "Only the clock origin changes when normal pacing is restored");
    expectElapsed(2.6, "Restoring normal speed does not move game time backwards");

    session.SetFeature(GameSpeed, owner, 25);
    Expect(scaled(25), "The pacing frequency follows the selected fractional speed");
    session.SetFeature(GameSpeed, owner, 0, false);
    Expect(stock() && !session.IsFeatureActive(GameSpeed), "Toggling game speed off restores stock pacing");
    expectElapsed(2.6, "Toggling off preserves the current time");

    session.SetFeature(GameSpeed, owner, 25);
    Put(fixture.world, Build::Player, Address{});
    Put(fixture.image, Build::LoginManager, Address{});
    auto unavailable = session.ReadState();
    Expect(unavailable.mode == SessionMode::Unknown && !unavailable.player, "Fixture has lost offline proof and the actor");
    std::optional<SessionState> snapshot;
    session.RefreshFeatures(snapshot);
    Expect(snapshot && snapshot->mode == SessionMode::Unknown && !snapshot->player,
        "One refresh supplies the current UI state and maintains the feature");
    Expect(stock() && !session.IsFeatureActive(GameSpeed) && session.IsFeatureSuspended(GameSpeed),
        "Loss of offline proof restores native speed without the player while remembering the requested rate");
    ExpectRejection([&] { session.SetFeature(GameSpeed, owner, 15); }, "Unknown mode blocks reapplying speed");
    Put(fixture.image, Build::LoginManager, fixture.login);
    Put(fixture.world, Build::Player, fixture.player);
    session.MaintainFeatures(session.ReadState());
    Expect(scaled(25) && session.IsFeatureActive(GameSpeed) && !session.IsFeatureSuspended(GameSpeed),
        "An offline reload reuses the requested game speed");

    const auto staleOffline = session.ReadState();
    Put(fixture.world, Build::Player, Address{});
    Put(fixture.login, Build::LoggedIn, std::uint8_t{1});
    session.MaintainFeatures(staleOffline);
    Expect(stock() && !session.IsFeatureActive(GameSpeed) && !session.IsFeatureSuspended(GameSpeed),
        "A stale Offline snapshot cannot stop normal pacing from restoring after confirmed login");
    Put(fixture.world, Build::Player, fixture.player);
    ExpectRejection([&] { session.SetFeature(GameSpeed, owner, 25); }, "Confirmed online mode blocks game speed");
    Put(fixture.login, Build::LoggedIn, std::uint8_t{0});
    session.MaintainFeatures(session.ReadState());
    Expect(stock(), "Returning offline does not reapply a selection cancelled by login");

    session.SetFeature(GameSpeed, owner, 25);
    session.DisableFeatures();
    Expect(stock() && !session.HasActiveFeatures(), "Disconnect restores native pacing and retires the feature");
}

void VerifyToggles(const SessionFixture& fixture) {
    constexpr int flags = 0x524;
    constexpr int noItemConsumption = 0x0100'0000;
    auto& session = *fixture.session;
    auto owner = *session.ReadState().player;
    const auto inventoryBranch = [&] {
        return Get<std::array<std::uint8_t, 5>>(fixture.image, InventoryUseBranch);
    };
    const auto quickBranch = [&] {
        return Get<std::array<std::uint8_t, 5>>(fixture.image, QuickUseBranch);
    };
    Put(fixture.player, flags, 0x08);
    session.SetFeature(TrainerFeature::InfiniteStamina, owner);
    session.SetFeature(TrainerFeature::InfiniteHealth, owner);
    Expect(Get<int>(fixture.player, flags) == 0x448 && Get<int>(fixture.player, Build::Health) == owner.maxHealth,
        "Health protection fills health and preserves the other flags");
    auto mismatchedInventoryBranch = StockInventoryUseBranch;
    mismatchedInventoryBranch[0] = 0x41;
    Put(fixture.image, InventoryUseBranch, mismatchedInventoryBranch);
    ExpectRejection([&] { session.SetFeature(TrainerFeature::InfiniteItems, owner); },
        "Unexpected inventory use code rejects protection");
    Expect(inventoryBranch() == mismatchedInventoryBranch && Get<int>(fixture.player, flags) == 0x448
        && !session.IsFeatureActive(TrainerFeature::InfiniteItems),
        "Failed inventory protection neither patches code nor leaves the item-use flag behind");
    Put(fixture.image, InventoryUseBranch, StockInventoryUseBranch);

    session.SetFeature(TrainerFeature::InfiniteItems, owner);
    Expect(inventoryBranch() == ProtectedInventoryUseBranch && quickBranch() == StockQuickUseBranch
        && Get<int>(fixture.player, flags) == (0x448 | noItemConsumption),
        "Inventory use skips consumption while quick use retains its original flag check");
    session.SetFeature(TrainerFeature::InfiniteItems, owner, 0, false);
    Expect(inventoryBranch() == StockInventoryUseBranch && quickBranch() == StockQuickUseBranch
        && Get<int>(fixture.player, flags) == 0x448,
        "Disabling item protection restores the menu branch and the item-use flag");

    session.SetFeature(TrainerFeature::InfiniteItems, owner);
    session.SetFeature(TrainerFeature::InfiniteMagic, owner);
    Expect(session.IsFeatureActive(TrainerFeature::InfiniteHealth) && session.HasActiveFeatures(), "Toggle bookkeeping");
    session.DisableFeatures();
    Expect(!session.HasActiveFeatures() && Get<int>(fixture.player, flags) == 0x08
        && inventoryBranch() == StockInventoryUseBranch && quickBranch() == StockQuickUseBranch,
        "Independent restore on disconnect");
}

void VerifyInventory(const SessionFixture& fixture) {
    constexpr int size = 0x1C;
    std::array<std::uint8_t, size * 5> keyRecords{}, carryRecords{};
    auto key = reinterpret_cast<Address>(keyRecords.data());
    auto carry = reinterpret_cast<Address>(carryRecords.data());
    auto inventory = fixture.wallet + 0x3A0;
    Put(inventory, 0x10, 5);
    Put(inventory, 0x20, 2);
    Put(inventory, 0x30, key);
    Put(inventory, 0x38, carry);
    Put(inventory, 0x60, 4);
    auto setRecord = [&](Address bank, int slot, int category, int id, int count, std::uint8_t active) {
        auto record = bank + slot * size;
        Put(record, 0, category);
        Put(record, 4, id);
        Put(record, 8, count);
        Put(record, 0x10, active);
    };
    setRecord(key, 0, 0, 2000000, 2, 1);
    setRecord(carry, 2, 0, 2000000, 15, 1);
    setRecord(carry, 3, 0, 2000000, 31, 0);
    setRecord(carry, 4, 0x10000000, 2000000, 5, 1);
    GameItem arrows{.category = ItemCategory::Weapon, .id = 2000000, .name = L"木箭", .maxQuantity = 999,
        .englishName = L"Wooden Arrow"};
    auto owner = *fixture.session->ReadState().player;
    const auto snapshot = fixture.session->ReadInventory(owner);
    Expect(snapshot && snapshot->size() == 3 && (*snapshot)[1].quantity == 15,
        "Inventory snapshot includes both active banks and ignores unused slots");
    Expect(fixture.CountInventoryItem(arrows, owner) == 17, "Both active ammunition banks and correct category");
    Put(carry + 2 * size, 8, -1);
    ExpectRejection([&] { fixture.CountInventoryItem(arrows, owner); }, "Malformed inventory count rejected");
    Put(carry + 2 * size, 8, 15);
    Put(fixture.data, Build::PlayerData, fixture.anotherWallet);
    Expect(!fixture.session->ReadInventory(owner), "A changed character cannot supply the previous inventory snapshot");
    ExpectRejection([&] { fixture.CountInventoryItem(arrows, owner); }, "Stale inventory owner rejected");
    Put(fixture.data, Build::PlayerData, fixture.wallet);
    Put(inventory, 0x20, 6);
    Expect(!fixture.session->ReadInventory(owner), "Invalid inventory ranges produce an unavailable snapshot");
    Put(inventory, 0x20, 2);

    constexpr int largeRequest = std::numeric_limits<int>::max();
    Expect(fixture.ClampGrantQuantity(arrows, 10, 17) == 10
        && fixture.ClampGrantQuantity(arrows, largeRequest, 17) == 982
        && fixture.ClampGrantQuantity(arrows, largeRequest, 1000) == 0,
        "Ammo requests respect remaining capacity, even for oversized requests and old over-cap balances");
    GameItem goods{.category = ItemCategory::Goods, .id = 1, .name = L"Goods", .maxQuantity = 99,
        .englishName = L"Goods"};
    auto keyItem = goods;
    keyItem.isKeyItem = true;
    Expect(fixture.ClampGrantQuantity(goods, largeRequest, 95) == 4
        && fixture.ClampGrantQuantity(keyItem, largeRequest, 0) == 1
        && fixture.ClampGrantQuantity(keyItem, largeRequest, 1) == 0,
        "Goods and key items respect their carried limits");
    auto armor = goods;
    armor.category = ItemCategory::Armor;
    armor.maxQuantity = 1;
    Expect(fixture.ClampGrantQuantity(armor, largeRequest, 3) == 1,
        "Separate equipment records retain the one-piece per-grant limit");

    Put(carry + 2 * size, 8, 997);
    fixture.SetInventoryCatalog({arrows});
    auto callerItem = arrows;
    callerItem.maxQuantity = 2000;
    const auto full = fixture.session->GrantItem(callerItem, largeRequest, owner);
    Expect(full.item.maxQuantity == 999 && full.requested == largeRequest && full.accepted == 0
        && full.added == 0 && full.quantityAfter == 999,
        "The canonical carry cap produces a zero-addition receipt without reaching insertion");
    ExpectRejection([&] { fixture.session->GrantItem(callerItem, 0, owner); }, "Zero grant quantity is rejected");
    Put(fixture.options, Build::LaunchSetting, std::uint8_t{1});
    ExpectRejection([&] { fixture.session->GrantItem(callerItem, largeRequest, owner); },
        "A full inventory does not bypass the offline gate");
    Put(fixture.options, Build::LaunchSetting, std::uint8_t{0});
}

void VerifyCollectionProgress(std::span<const GameItem> catalog) {
    using enum ItemCategory;
    using enum CollectionGroup;
    std::vector inventory{
        InventoryItem{Weapon, 307103, 1}, InventoryItem{Weapon, 1054005, 1}, InventoryItem{Weapon, 1051000, 1},
        InventoryItem{Weapon, 9000015, 1}, InventoryItem{Weapon, 9002410, 1}, InventoryItem{Weapon, 9001300, 1},
        InventoryItem{Weapon, 9012000, 1}, InventoryItem{Goods, 3000, 2}, InventoryItem{Goods, 3000, 1},
        InventoryItem{Goods, 4000, 1}, InventoryItem{Goods, 5910, 1}, InventoryItem{Goods, 5000, 0},
        InventoryItem{Armor, 5000, 1}, InventoryItem{Goods, 3710, 1}, InventoryItem{Goods, 5200, 1},
    };
    const auto progress = CalculateCollectionProgress(catalog, inventory);
    Expect(progress && progress->size() == 113 && CollectionTargetCount(RareWeapons) == 47
        && CollectionTargetCount(Sorceries) == 24 && CollectionTargetCount(Pyromancies) == 19
        && CollectionTargetCount(Miracles) == 23, "The installed items resolve all four achievement lists");

    const auto owned = [&](CollectionGroup group) {
        return std::ranges::count_if(*progress, [group](const CollectionItemStatus& item) {
            return item.owned && InCollection(item.group, group);
        });
    };
    const auto normal = std::ranges::find(*progress, 307000, &CollectionItemStatus::id);
    const auto cursed = std::ranges::find(*progress, 311000, &CollectionItemStatus::id);
    Expect(normal != progress->end() && cursed != progress->end() && normal->owned && !cursed->owned
        && normal->name != cursed->name, "Artorias variants remain distinct across upgrade and crafting paths");
    Expect(owned(RareWeapons) == 4 && owned(Sorceries) == 1 && owned(Pyromancies) == 1
        && owned(Miracles) == 1 && owned(AllSpells) == 3 && CollectionTargetCount(AllSpells) == 66,
        "Upgraded and ascended shields, repeated copies, DLC, zero quantities, and mismatched categories count correctly");

    inventory.push_back({Weapon, 312705, 1});
    const auto withCursed = CalculateCollectionProgress(catalog, inventory);
    Expect(withCursed && std::ranges::any_of(*withCursed, [](const CollectionItemStatus& item) {
        return item.id == 311000 && item.owned;
    }), "An upgraded cursed sword crafted from another recipe counts toward its own entry");
    Expect(!CalculateCollectionProgress({}, inventory), "An unresolved catalog cannot report missing collectibles");
}

void VerifyInstalledBuild() {
    auto path = FindInstalledExe();
    if (path.empty()) return;
    Expect(IsSupportedExe(path), "Installed executable identity and version anchors");
    const auto shared = LoadSharedItemCatalog(path);
    Expect(shared == LoadSharedItemCatalog(path), "Unchanged archives share the verified item catalog");
    const auto& items = *shared;
    Expect(items.size() == 11492
        && std::ranges::count_if(items, [](const GameItem& item) { return !item.isInternal; }) == 11321,
        "Installed item catalog contains the expected visible and internal rows");
    Expect(std::ranges::any_of(items, [](const GameItem& item) {
        return item.name == L"木箭" && item.englishName == L"Wooden Arrow" && item.maxQuantity == 999;
    }), "Wooden Arrow names and quantity cap");
    VerifyCollectionProgress(items);
    std::cout << "PASS installed Steam executable SHA-256, anchors, and 11,492 catalog entries\n";
    std::cout << "PASS 113 collection items, crafted and upgraded weapons, spell totals, and missing-item matching\n";
}
}

int main() {
    try {
        SessionFixture fixture;
        VerifyStateAndEdits(fixture);
        VerifyGameSpeed(fixture);
        VerifyToggles(fixture);
        RunFeatureChecks(fixture);
        VerifyInventory(fixture);
        std::cout << "PASS synthetic offline gates, edits, restoration, game speed, movement, item parameters, durability, and inventory\n";
        RunHotkeyChecks();
        std::cout << "PASS physical keypad normalization, modifiers, repeat control, and background keyboard registration\n";
        VerifyInstalledBuild();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
}
