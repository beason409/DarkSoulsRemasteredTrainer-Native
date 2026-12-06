#pragma once

#include "TrainerCore.hpp"

#include <cstring>

namespace dsr::checks {
inline constexpr Address WorldStepLoad = 0x15CEC9;
inline constexpr Address WorldStepLiteral = 0x12CCC78;
inline constexpr std::array<std::uint8_t, 8> StockWorldStepLoad{0xF3, 0x0F, 0x10, 0x35, 0xA7, 0xFD, 0x16, 0x01};
inline constexpr std::uint32_t StockWorldStepBits = 0x3C88'8889;
inline constexpr Address PacerManager = 0x1CF5B78;
inline constexpr Address PacerFrequency = 0x1CF8EC0;
inline constexpr Address PacerOrigin = 0x678;
inline constexpr Address PacerLatestCounter = 0x688;
inline constexpr std::uint64_t NativeCounterFrequency = 10'000'000;
struct PacerRead {
    Address rva;
    std::array<std::uint8_t, 7> stock;
};
inline constexpr std::array PacerReads{
    PacerRead{0xCE2EB2, {0x48, 0xF7, 0x35, 0x07, 0x60, 0x01, 0x01}},
    PacerRead{0xCE348A, {0x48, 0xF7, 0x35, 0x2F, 0x5A, 0x01, 0x01}},
    PacerRead{0xCE34C0, {0x48, 0xF7, 0x35, 0xF9, 0x59, 0x01, 0x01}},
    PacerRead{0xCE35DA, {0x48, 0xF7, 0x35, 0xDF, 0x58, 0x01, 0x01}},
};
inline constexpr Address InventoryUseBranch = 0x74A298;
inline constexpr Address QuickUseBranch = 0x74A2F8;
inline constexpr std::array<std::uint8_t, 5> StockInventoryUseBranch{0x45, 0x84, 0xC0, 0x75, 0x29};
inline constexpr std::array<std::uint8_t, 5> ProtectedInventoryUseBranch{0x45, 0x84, 0xC0, 0xEB, 0x29};
inline constexpr std::array<std::uint8_t, 5> StockQuickUseBranch{0x45, 0x84, 0xC0, 0x75, 0xDD};

template<class T>
void Put(Address base, std::size_t offset, T value) {
    std::memcpy(reinterpret_cast<void*>(base + offset), &value, sizeof(T));
}

template<class T>
T Get(Address base, std::size_t offset) {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(base + offset), sizeof(T));
    return value;
}

inline void Expect(bool verified, const char* description) {
    if (!verified) throw std::runtime_error(description);
}
}

namespace dsr {
struct SessionFixture {
private:
    std::vector<std::uint8_t> allocation = std::vector<std::uint8_t>(Build::ImageSize + 0xA000);

public:
    const Address image = reinterpret_cast<Address>(allocation.data());
    const Address world = image + Build::ImageSize;
    const Address camera = world + 0x1000;
    const Address player = world + 0x2000;
    const Address data = world + 0x3000;
    const Address wallet = world + 0x4000;
    const Address options = world + 0x5000;
    const Address network = world + 0x6000;
    const Address login = world + 0x7000;
    const Address anotherWallet = world + 0x8000;
    const Address pacer = world + 0x9000;
    std::unique_ptr<GameSession> session;

    SessionFixture() : session(new GameSession(ProcessMemory(GetCurrentProcessId()), image, {})) {
        using checks::Put;
        Put(image, Build::WorldManager, world);
        Put(image, Build::CameraManager, camera);
        Put(image, Build::DataManager, data);
        Put(image, Build::NetworkManager, network);
        Put(image, Build::LoginManager, login);
        Put(image, checks::WorldStepLoad, checks::StockWorldStepLoad);
        Put(image, checks::WorldStepLiteral, checks::StockWorldStepBits);
        Put(image, checks::PacerManager, pacer);
        Put(image, checks::PacerFrequency, checks::NativeCounterFrequency);
        for (const auto& read : checks::PacerReads) Put(image, read.rva, read.stock);
        Put(image, checks::InventoryUseBranch, checks::StockInventoryUseBranch);
        Put(image, checks::QuickUseBranch, checks::StockQuickUseBranch);
        Put(world, Build::Player, player);
        Put(data, Build::PlayerData, wallet);
        Put(data, Build::NetworkOptions, options);
        Put(camera, Build::FollowCameraTarget, player);
        Put(player, Build::Health, 410);
        Put(player, Build::MaxHealth, 658);
        Put(player, Build::Stamina, -10);
        Put(player, Build::MaxStamina, 110);
        Put(wallet, Build::Souls, 500);
        Put(anotherWallet, Build::Souls, 90);
    }

    int CountInventoryItem(const GameItem& item, const PlayerState& playerState) const {
        return session->CountInventoryItem(item, playerState);
    }

    static int ClampGrantQuantity(const GameItem& item, int requested, int owned) {
        return GameSession::ClampGrantQuantity(item, requested, owned);
    }

    void SetInventoryCatalog(std::vector<GameItem> items) const {
        session->executablePath_ = L"fixture-only.exe";
        session->itemCatalog_ = std::make_shared<const std::vector<GameItem>>(std::move(items));
    }
};
}
