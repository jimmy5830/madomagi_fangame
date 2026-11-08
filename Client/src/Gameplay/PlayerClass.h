#pragma once

// Client-side class abstraction. A class turns local input into an attack INTENT packet
// (written straight into a send-buffer slab) and owns its own cooldown / visual state.
// Hit results are never decided here; they arrive as S2C_*Hit packets from the server.

#include "Common/Game/CombatClass.h"
#include "Common/Math/MathTypes.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace client::gameplay
{

struct AttackContext
{
    std::uint32_t inputSeq;
    std::uint32_t clientTick;
    std::uint64_t nowMs;
    math::Vec3 feetPosition;
    math::Vec3 aimDirection; // camera forward, normalized
    float yaw;
};

class PlayerClass
{
public:
    virtual ~PlayerClass() = default;

    [[nodiscard]] virtual game::ClassType GetType() const noexcept = 0;

    // Writes the attack packet into `sendBuffer` if off cooldown.
    // Returns bytes written (0 = no attack issued).
    [[nodiscard]] virtual std::size_t TryPrimaryAttack(const AttackContext& ctx,
                                                       std::span<std::byte> sendBuffer) noexcept = 0;

protected:
    [[nodiscard]] bool ConsumeCooldown(std::uint64_t nowMs, std::uint32_t cooldownMs) noexcept
    {
        if (nowMs < m_nextAttackMs)
        {
            return false;
        }
        m_nextAttackMs = nowMs + cooldownMs;
        return true;
    }

private:
    std::uint64_t m_nextAttackMs = 0;
};

[[nodiscard]] std::unique_ptr<PlayerClass> CreatePlayerClass(game::ClassType type);

} // namespace client::gameplay
