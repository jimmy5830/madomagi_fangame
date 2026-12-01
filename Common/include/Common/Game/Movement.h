#pragma once

// Vertical movement (jump + gravity) shared by Client prediction and the Server GameRoom.
// Both sides call the same function with the same fixed dt, so a predicted jump lands on the
// exact tick the server's does. The ground is the plane y = 0.

#include "Common/Game/SimConfig.h"

namespace game
{

// On the ground and not moving up: the only state from which a jump may start.
[[nodiscard]] constexpr bool IsGrounded(float height, float verticalVelocity) noexcept
{
    return height <= 0.0f && verticalVelocity <= 0.0f;
}

// Advances (height, verticalVelocity) by one tick. A jump request is honoured only when grounded,
// and launches straight up, against gravity, at kJumpSpeed. Gravity is constant, so the closed form
// y += v*dt - g*dt^2/2 is exact and the result does not depend on the tick rate.
// Returns true if a jump started this tick.
inline bool StepVertical(float& height, float& verticalVelocity, bool jumpRequested, float dt) noexcept
{
    constexpr float g = MovementTuning::kGravity;

    bool jumped = false;
    if (jumpRequested && IsGrounded(height, verticalVelocity))
    {
        verticalVelocity = MovementTuning::kJumpSpeed;
        jumped = true;
    }

    height += verticalVelocity * dt - 0.5f * g * dt * dt;
    verticalVelocity -= g * dt;

    if (height <= 0.0f) // landed (or never left): rest on the ground
    {
        height = 0.0f;
        verticalVelocity = 0.0f;
    }
    return jumped;
}

} // namespace game
