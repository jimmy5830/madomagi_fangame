#pragma once

// Vertical movement (jump + gravity) shared by Client prediction and the Server GameRoom.
// Both sides call the same function with the same fixed dt, so a predicted jump lands on the
// exact tick the server's does. The ground is the plane y = 0, or a higher floor under the feet (`ground`: the top of a
// map wall she stands on, game::GroundHeight in Map.h, e.g. DungeonTest3's upper floor).

#include "Common/Game/SimConfig.h"

namespace game
{

// On the ground and not moving up: the only state from which a jump may start.
[[nodiscard]] constexpr bool IsGrounded(float height, float verticalVelocity, float ground = 0.0f) noexcept
{
    return height <= ground && verticalVelocity <= 0.0f;
}

// Advances (height, verticalVelocity) by one tick. A jump request is honoured only when grounded,
// and launches straight up, against gravity, at kJumpSpeed. Gravity is constant, so the closed form
// y += v*dt - g*dt^2/2 is exact and the result does not depend on the tick rate.
// Walking off a raised floor, `ground` drops back to 0 and she falls. Returns true if a jump started this tick.
inline bool StepVertical(float& height, float& verticalVelocity, bool jumpRequested, float dt,
                         float ground = 0.0f) noexcept
{
    constexpr float g = MovementTuning::kGravity;

    bool jumped = false;
    if (jumpRequested && IsGrounded(height, verticalVelocity, ground))
    {
        verticalVelocity = MovementTuning::kJumpSpeed;
        jumped = true;
    }

    height += verticalVelocity * dt - 0.5f * g * dt * dt;
    verticalVelocity -= g * dt;

    if (height <= ground) // landed (or never left): rest on the ground
    {
        height = ground;
        verticalVelocity = 0.0f;
    }
    return jumped;
}

} // namespace game
