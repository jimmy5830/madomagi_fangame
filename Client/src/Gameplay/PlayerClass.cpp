#include "Gameplay/PlayerClass.h"

#include "Common/Net/Packets.h"
#include "Gameplay/FrostArcher.h"
#include "Gameplay/LightningSwordsman.h"

#include <cstring>

namespace client::gameplay
{

namespace
{

template <net::Packet T>
[[nodiscard]] std::size_t WritePacket(const T& packet, std::span<std::byte> out) noexcept
{
    if (out.size() < sizeof(T))
    {
        return 0;
    }
    std::memcpy(out.data(), &packet, sizeof(T));
    return sizeof(T);
}

} // namespace

std::unique_ptr<PlayerClass> CreatePlayerClass(game::ClassType type)
{
    switch (type)
    {
    case game::ClassType::FrostArcher:
        return std::make_unique<FrostArcher>();
    case game::ClassType::LightningSwordsman:
        return std::make_unique<LightningSwordsman>();
    default:
        return nullptr;
    }
}

std::size_t FrostArcher::TryPrimaryAttack(const AttackContext& ctx, std::span<std::byte> sendBuffer) noexcept
{
    if (sendBuffer.size() < sizeof(net::C2S_FireArrow) ||
        !ConsumeCooldown(ctx.nowMs, game::FrostArcherTuning::kCooldownMs))
    {
        return 0;
    }

    auto packet = net::MakePacket<net::C2S_FireArrow>();
    packet.inputSeq = ctx.inputSeq;
    packet.clientTick = ctx.clientTick;
    packet.aimDirection = math::Normalize(ctx.aimDirection);
    return WritePacket(packet, sendBuffer);
}

std::size_t LightningSwordsman::TryPrimaryAttack(const AttackContext& ctx, std::span<std::byte> sendBuffer) noexcept
{
    if (sendBuffer.size() < sizeof(net::C2S_SwordSlash) ||
        !ConsumeCooldown(ctx.nowMs, game::LightningSwordsmanTuning::kCooldownMs))
    {
        return 0;
    }

    auto packet = net::MakePacket<net::C2S_SwordSlash>();
    packet.inputSeq = ctx.inputSeq;
    packet.clientTick = ctx.clientTick;
    packet.swingYaw = ctx.yaw;
    return WritePacket(packet, sendBuffer);
}

} // namespace client::gameplay
