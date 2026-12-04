#include "Gameplay/PlayerClass.h"

#include "Common/Net/Packets.h"
#include "Gameplay/Characters/CharacterBase.h"
#include "Gameplay/FrostArcher.h"
#include "Gameplay/LightningSwordsman.h"
#include "Gameplay/MusketGunner.h"

#include <algorithm>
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
    case game::ClassType::MusketGunner:
        return std::make_unique<MusketGunner>();
    default:
        return nullptr;
    }
}

std::unique_ptr<PlayerClass> CreatePlayerClass(const CharacterBase& character)
{
    return CreatePlayerClass(character.DefaultClass());
}

// ----- Frost Archer -----------------------------------------------------------
void FrostArcher::Enter(BowState state) noexcept
{
    m_state = state;
    m_stateSeconds = 0.0f;
}

std::size_t FrostArcher::Tick(const AttackContext& ctx, const AttackInput& input, float dt,
                              std::span<std::byte> sendBuffer) noexcept
{
    m_stateSeconds += dt;
    m_drawQueued = (m_drawQueued || input.pressed) && input.down && !input.cancel;

    if (input.cancel)
    {
        if (m_state == BowState::Draw || m_state == BowState::Hold)
        {
            Enter(BowState::Idle); // Esc: the arrow is put away, nothing is fired
        }
        return 0;
    }

    switch (m_state)
    {
    case BowState::Idle:
        if (m_drawQueued && IsOffCooldown(ctx.nowMs))
        {
            m_drawQueued = false;
            Enter(BowState::Draw);
        }
        return 0;

    case BowState::Draw:
    case BowState::Hold:
        if (input.down)
        {
            if (m_state == BowState::Draw && m_stateSeconds >= kDrawSeconds)
            {
                Enter(BowState::Hold);
            }
            return 0;
        }
        break; // released: fire below

    case BowState::Release:
        if (m_stateSeconds >= kReleaseSeconds)
        {
            Enter(BowState::Recover);
        }
        return 0;

    case BowState::Recover:
        if (m_stateSeconds >= kRecoverSeconds)
        {
            Enter(BowState::Idle);
        }
        return 0;
    }

    // The release: the arrow leaves now, and the cooldown starts from this moment.
    Enter(BowState::Release);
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

MovementLimits FrostArcher::Limits() const noexcept
{
    switch (m_state)
    {
    case BowState::Draw:
    case BowState::Hold:
        return {.allowRun = false, .allowJump = false, .faceAim = true};
    case BowState::Release:
        return {.allowRun = true, .allowJump = true, .faceAim = true}; // follow-through still faces the shot
    default:
        return {};
    }
}

ActionPose FrostArcher::Pose() const noexcept
{
    switch (m_state)
    {
    case BowState::Draw:
        return ActionPose::BowDraw;
    case BowState::Hold:
        return ActionPose::BowHold;
    case BowState::Release:
        return ActionPose::BowRelease;
    default:
        return ActionPose::None; // Recover fades the layer out
    }
}

AimState FrostArcher::Aim() const noexcept
{
    float progress = 0.0f;
    if (m_state == BowState::Draw)
    {
        progress = std::clamp(m_stateSeconds / kDrawSeconds, 0.0f, 1.0f);
    }
    else if (m_state == BowState::Hold)
    {
        progress = 1.0f;
    }
    return {.ranged = true,
            .readied = IsArrowNocked(),
            .followThrough = m_state == BowState::Release,
            .progress = progress};
}

// ----- Musket Gunner ------------------------------------------------------------
void MusketGunner::Enter(MusketState state) noexcept
{
    m_state = state;
    m_stateSeconds = 0.0f;
}

std::size_t MusketGunner::Tick(const AttackContext& ctx, const AttackInput& input, float dt,
                               std::span<std::byte> sendBuffer) noexcept
{
    m_stateSeconds += dt;
    m_aimQueued = (m_aimQueued || input.pressed) && input.down && !input.cancel;

    if (input.cancel)
    {
        if (m_state == MusketState::Raise || m_state == MusketState::Aim)
        {
            Enter(MusketState::Recover); // Esc: the musket comes down, nothing is fired
        }
        return 0;
    }

    // A held press brings the musket (back) up as soon as the cooldown allows; out of the shot's recoil it is
    // already up, so it goes straight to Aim.
    const bool aimNow = m_aimQueued && IsOffCooldown(ctx.nowMs);
    switch (m_state)
    {
    case MusketState::Idle:
        if (aimNow)
        {
            m_aimQueued = false;
            Enter(MusketState::Raise);
        }
        return 0;

    case MusketState::Raise:
    case MusketState::Aim:
        if (input.down)
        {
            if (m_state == MusketState::Raise && m_stateSeconds >= kRaiseSeconds)
            {
                Enter(MusketState::Aim);
            }
            return 0;
        }
        break; // released: fire below

    case MusketState::Fire:
    case MusketState::Recover:
        if (aimNow)
        {
            m_aimQueued = false;
            Enter(MusketState::Aim);
        }
        else if (m_state == MusketState::Fire && m_stateSeconds >= kFireSeconds)
        {
            Enter(MusketState::Recover);
        }
        else if (m_state == MusketState::Recover && m_stateSeconds >= kRecoverSeconds)
        {
            Enter(MusketState::Idle);
        }
        return 0;
    }

    // The shot: it leaves now, and the cooldown starts from this moment.
    Enter(MusketState::Fire);
    if (sendBuffer.size() < sizeof(net::C2S_FireArrow) ||
        !ConsumeCooldown(ctx.nowMs, game::MusketTuning::kCooldownMs))
    {
        return 0;
    }
    auto packet = net::MakePacket<net::C2S_FireArrow>();
    packet.inputSeq = ctx.inputSeq;
    packet.clientTick = ctx.clientTick;
    packet.aimDirection = math::Normalize(ctx.aimDirection);
    return WritePacket(packet, sendBuffer);
}

MovementLimits MusketGunner::Limits() const noexcept
{
    switch (m_state)
    {
    case MusketState::Raise:
    case MusketState::Aim:
        return {.allowRun = false, .allowJump = false, .faceAim = true};
    case MusketState::Fire:
        return {.allowRun = true, .allowJump = true, .faceAim = true}; // the recoil still faces the shot
    default:
        return {};
    }
}

ActionPose MusketGunner::Pose() const noexcept
{
    switch (m_state)
    {
    case MusketState::Raise:
        return ActionPose::MusketRaise;
    case MusketState::Aim:
        return ActionPose::MusketAim;
    case MusketState::Fire:
        return ActionPose::MusketFire;
    default:
        return ActionPose::None; // Recover fades the layer out
    }
}

AimState MusketGunner::Aim() const noexcept
{
    const float progress = m_state == MusketState::Raise ? std::clamp(m_stateSeconds / kRaiseSeconds, 0.0f, 1.0f)
                           : m_state == MusketState::Aim ? 1.0f
                                                         : 0.0f;
    return {.ranged = true,
            .readied = m_state == MusketState::Raise || m_state == MusketState::Aim,
            .followThrough = m_state == MusketState::Fire,
            .progress = progress};
}

// ----- Lightning Swordsman ------------------------------------------------------
void LightningSwordsman::Enter(SlashState state) noexcept
{
    m_state = state;
    m_stateSeconds = 0.0f;
}

std::size_t LightningSwordsman::Tick(const AttackContext& ctx, const AttackInput& input, float dt,
                                     std::span<std::byte> sendBuffer) noexcept
{
    m_stateSeconds += dt;
    m_slashQueued = (m_slashQueued || input.pressed || input.down) && input.down && !input.cancel;

    switch (m_state)
    {
    case SlashState::Idle:
        if (m_slashQueued && ctx.grounded && ConsumeCooldown(ctx.nowMs, game::LightningSwordsmanTuning::kCooldownMs))
        {
            m_slashQueued = false;
            Enter(SlashState::Windup);
        }
        return 0;

    case SlashState::Windup:
        if (input.cancel)
        {
            Enter(SlashState::Idle); // Esc before the blade lands: no hit
            return 0;
        }
        if (m_stateSeconds < kImpactSeconds)
        {
            return 0;
        }
        break; // the blade comes down: send the slash below

    case SlashState::Strike:
        if (m_stateSeconds >= kSlashSeconds - kImpactSeconds)
        {
            Enter(SlashState::Idle);
        }
        return 0;
    }

    Enter(SlashState::Strike);
    if (sendBuffer.size() < sizeof(net::C2S_SwordSlash))
    {
        return 0;
    }
    auto packet = net::MakePacket<net::C2S_SwordSlash>();
    packet.inputSeq = ctx.inputSeq;
    packet.clientTick = ctx.clientTick;
    packet.swingYaw = ctx.yaw;
    return WritePacket(packet, sendBuffer);
}

MovementLimits LightningSwordsman::Limits() const noexcept
{
    if (m_state == SlashState::Idle)
    {
        return {};
    }
    return {.allowMove = false, .allowRun = false, .allowJump = false, .faceAim = true};
}

ActionPose LightningSwordsman::Pose() const noexcept
{
    return m_state == SlashState::Idle ? ActionPose::None : ActionPose::SwordSlash;
}

} // namespace client::gameplay
