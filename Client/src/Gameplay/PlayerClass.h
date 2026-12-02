#pragma once

// Client-side class abstraction. A class turns local input into an attack INTENT packet
// (written straight into a send-buffer slab) and owns its own cooldown / action state.
// Hit results are never decided here; they arrive as S2C_*Hit packets from the server.
//
// Besides the packet, a class reports what its current action allows (MovementLimits) and which upper-body pose
// the character should show (ActionPose). The character maps the pose to one of its own clips, so a class never
// names animation assets.

#include "Common/Game/CombatClass.h"
#include "Common/Math/MathTypes.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace client::gameplay
{

class CharacterBase;

struct AttackContext
{
    std::uint32_t inputSeq;
    std::uint32_t clientTick;
    std::uint64_t nowMs;
    math::Vec3 feetPosition;
    math::Vec3 aimDirection; // camera forward, normalized
    float yaw;
    bool grounded = true; // feet on the ground (not mid-jump)
};

// Primary-attack button for one fixed tick.
struct AttackInput
{
    bool pressed = false; // press edge, latched per rendered frame (a frame may run no tick, see main.cpp)
    bool down = false;    // level
    bool cancel = false;  // the mouse is not captured (Esc): abort a charge without attacking
};

// What the class's current action allows the character to do this tick.
struct MovementLimits
{
    bool allowMove = true; // false: rooted in place (a whole-body action owns the legs)
    bool allowRun = true;
    bool allowJump = true;
    bool faceAim = false; // turn toward the camera yaw instead of the movement direction
};

// Upper-body action pose; CharacterBase::ActionClip maps it to the character's clip.
enum class ActionPose : std::uint8_t
{
    None, // locomotion only
    BowDraw,
    BowHold,
    BowRelease,
    SwordSlash,
};

class PlayerClass
{
public:
    virtual ~PlayerClass() = default;

    [[nodiscard]] virtual game::ClassType GetType() const noexcept = 0;

    // Advances the class by one fixed tick (`dt` seconds). When an attack is issued, its packet is written into
    // `sendBuffer`. Returns bytes written (0 = no attack this tick).
    [[nodiscard]] virtual std::size_t Tick(const AttackContext& ctx, const AttackInput& input, float dt,
                                           std::span<std::byte> sendBuffer) noexcept = 0;

    [[nodiscard]] virtual MovementLimits Limits() const noexcept { return {}; }
    [[nodiscard]] virtual ActionPose Pose() const noexcept { return ActionPose::None; }

protected:
    [[nodiscard]] bool IsOffCooldown(std::uint64_t nowMs) const noexcept { return nowMs >= m_nextAttackMs; }

    [[nodiscard]] bool ConsumeCooldown(std::uint64_t nowMs, std::uint32_t cooldownMs) noexcept
    {
        if (!IsOffCooldown(nowMs))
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
// The combat class a character starts with when it is assigned to the player.
[[nodiscard]] std::unique_ptr<PlayerClass> CreatePlayerClass(const CharacterBase& character);

} // namespace client::gameplay
