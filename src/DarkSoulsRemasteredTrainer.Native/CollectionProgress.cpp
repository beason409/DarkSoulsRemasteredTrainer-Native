#include "CollectionProgress.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <tuple>

namespace dsr {
namespace {

constexpr int ArtoriasGreatsword = 307000;
constexpr int CursedArtoriasGreatsword = 311000;

struct WeaponFamily {
    int first;
    int last = first;
    int additional = -1;
    int reinforcementLimit = 5;
    bool standardShield = false;

    bool Includes(int id) const {
        if (id < first) return false;
        if (standardShield) {
            // Normal, Crystal, Lightning, Magic, Divine, and Fire use separate rows.
            constexpr std::array shieldLimits{15, 5, 5, -1, 10, -1, 10, -1, 10};
            const int relative = id - first;
            const auto path = static_cast<std::size_t>(relative / 100);
            return path < shieldLimits.size() && relative % 100 <= shieldLimits[path];
        }
        const int base = id - id % 100;
        return id - base <= reinforcementLimit && (base <= last || base == additional);
    }
};

// Knight's Honor uses the base-game list. A boss weapon can have different
// row IDs depending on the original equipment used to craft it.
// https://darksouls.wikidot.com/rare-weapons
// https://github.com/soulsmods/Paramdex/blob/master/DS1R/Names/EquipParamWeapon.txt
constexpr std::array rareWeapons{
    WeaponFamily{104000}, WeaponFamily{208000}, WeaponFamily{209000}, WeaponFamily{211000},
    WeaponFamily{306000}, WeaponFamily{ArtoriasGreatsword, 307100}, WeaponFamily{309000}, WeaponFamily{310000},
    WeaponFamily{CursedArtoriasGreatsword, 312700}, WeaponFamily{314000, 315700}, WeaponFamily{354000}, WeaponFamily{355000},
    WeaponFamily{406000, 406500}, WeaponFamily{453000}, WeaponFamily{503000, 503200}, WeaponFamily{603000},
    WeaponFamily{702000}, WeaponFamily{704000, 704600}, WeaponFamily{752000}, WeaponFamily{753000},
    WeaponFamily{851000}, WeaponFamily{854000}, WeaponFamily{856000, 857100}, WeaponFamily{903000, 903100},
    WeaponFamily{.first = 904000, .reinforcementLimit = 0}, WeaponFamily{1004000}, WeaponFamily{1006000},
    WeaponFamily{1051000, 1051900, 1054000}, WeaponFamily{1052000, 1053000}, WeaponFamily{1101000}, WeaponFamily{1105000},
    WeaponFamily{1151000, 1151800}, WeaponFamily{1203000}, WeaponFamily{1205000, 1205300},
    WeaponFamily{.first = 1304000, .last = 1304500, .reinforcementLimit = 0}, WeaponFamily{1411000, 1414600},
    WeaponFamily{1456000}, WeaponFamily{1457000}, WeaponFamily{1473000}, WeaponFamily{1474000},
    WeaponFamily{1503000}, WeaponFamily{1505000}, WeaponFamily{1507000, 1510600},
    WeaponFamily{.first = 9000000, .standardShield = true}, WeaponFamily{.first = 9001000, .standardShield = true},
    WeaponFamily{.first = 9002000, .standardShield = true}, WeaponFamily{.first = 9003000, .standardShield = true},
};

// These are EquipParamGoods IDs for Wisdom of a Sage, Bond of a Pyromancer,
// and Prayer of a Maiden. Names are taken from the installed game's archives.
constexpr std::array sorceries{
    3000, 3010, 3020, 3030, 3040, 3050, 3060, 3070, 3100, 3110, 3120, 3300,
    3310, 3400, 3410, 3500, 3510, 3520, 3530, 3540, 3550, 3600, 3610, 3700,
};
constexpr std::array pyromancies{
    4000, 4010, 4020, 4030, 4040, 4050, 4060, 4100, 4110, 4200, 4210, 4220,
    4300, 4310, 4360, 4400, 4500, 4510, 4520,
};
constexpr std::array miracles{
    5000, 5010, 5020, 5030, 5040, 5050, 5100, 5110, 5210, 5300, 5310, 5320,
    5400, 5500, 5510, 5520, 5600, 5610, 5700, 5800, 5810, 5900, 5910,
};

constexpr std::size_t spellCount = sorceries.size() + pyromancies.size() + miracles.size();
static_assert(rareWeapons.size() == 47 && spellCount == 66);

const GameItem* FindCatalogItem(std::span<const GameItem> catalog, ItemCategory category, int id) {
    const auto key = [](const GameItem& item) { return std::tuple{item.isInternal, item.category, item.id}; };
    const auto wanted = std::tuple{false, category, id};
    const auto found = std::ranges::lower_bound(catalog, wanted, {}, key);
    return found != catalog.end() && key(*found) == wanted ? &*found : nullptr;
}

} // namespace

std::size_t CollectionTargetCount(CollectionGroup group) {
    using enum CollectionGroup;
    switch (group) {
    case RareWeapons: return rareWeapons.size();
    case AllSpells: return spellCount;
    case Sorceries: return sorceries.size();
    case Pyromancies: return pyromancies.size();
    case Miracles: return miracles.size();
    case Count: return 0;
    }
    return 0;
}

std::optional<std::vector<CollectionItemStatus>> CalculateCollectionProgress(
    std::span<const GameItem> catalog, std::span<const InventoryItem> inventory) {
    using enum CollectionGroup;
    std::vector<CollectionItemStatus> result;
    result.reserve(rareWeapons.size() + spellCount);
    for (const auto& family : rareWeapons) {
        const auto* item = FindCatalogItem(catalog, ItemCategory::Weapon, family.first);
        if (!item) return std::nullopt;
        const bool owned = std::ranges::any_of(inventory, [&family](const InventoryItem& entry) {
            return entry.category == ItemCategory::Weapon && family.Includes(entry.id);
        });
        CollectionItemStatus status{item->id, RareWeapons, item->name, item->englishName, owned};
        if (family.first == ArtoriasGreatsword || family.first == CursedArtoriasGreatsword) {
            const bool cursed = family.first == CursedArtoriasGreatsword;
            status.name += cursed ? L"（诅咒版）" : L"（非诅咒版）";
            if (!status.englishName.empty())
                status.englishName += cursed ? L" (Cursed)" : L" (Uncursed)";
        }
        result.push_back(std::move(status));
    }

    const std::array groups{
        std::pair{Sorceries, std::span<const int>(sorceries)},
        std::pair{Pyromancies, std::span<const int>(pyromancies)},
        std::pair{Miracles, std::span<const int>(miracles)},
    };
    for (const auto& [group, ids] : groups) {
        for (const int id : ids) {
            const auto* item = FindCatalogItem(catalog, ItemCategory::Goods, id);
            if (!item || !item->isSpell) return std::nullopt;
            const bool owned = std::ranges::any_of(inventory, [id](const InventoryItem& entry) {
                return entry.category == ItemCategory::Goods && entry.id == id
                    && entry.quantity > 0 && entry.quantity <= std::numeric_limits<short>::max();
            });
            result.push_back({id, group, item->name, item->englishName, owned});
        }
    }
    return result;
}

} // namespace dsr
