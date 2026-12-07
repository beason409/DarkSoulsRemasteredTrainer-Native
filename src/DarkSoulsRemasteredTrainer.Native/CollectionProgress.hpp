#pragma once

#include "TrainerCore.hpp"

namespace dsr {

enum class CollectionGroup { RareWeapons, AllSpells, Sorceries, Pyromancies, Miracles, Count };

struct CollectionItemStatus {
    int id;
    CollectionGroup group;
    std::wstring name;
    std::wstring englishName;
    bool owned;
    bool operator==(const CollectionItemStatus&) const = default;
};

constexpr bool InCollection(CollectionGroup item, CollectionGroup filter) {
    return item == filter || (filter == CollectionGroup::AllSpells && item != CollectionGroup::RareWeapons);
}

std::size_t CollectionTargetCount(CollectionGroup group);
std::optional<std::vector<CollectionItemStatus>> CalculateCollectionProgress(
    std::span<const GameItem> catalog, std::span<const InventoryItem> inventory);

} // namespace dsr
