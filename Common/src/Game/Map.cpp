#include "Common/Game/Map.h"

#include <algorithm>
#include <cmath>

namespace game
{

math::Vec3 ResolveWalls(math::Vec3 feet, float radius, std::span<const WallBox> walls) noexcept
{
    // Two passes: a push out of one wall can move the circle into a neighbour (inside corners).
    for (int pass = 0; pass < 2; ++pass)
    {
        for (const WallBox& wall : walls)
        {
            if (feet.y >= wall.max.y)
            {
                continue; // standing on top of it, or jumping over it
            }
            const float closestX = math::Clamp(feet.x, wall.min.x, wall.max.x);
            const float closestZ = math::Clamp(feet.z, wall.min.z, wall.max.z);
            const float dx = feet.x - closestX;
            const float dz = feet.z - closestZ;
            const float distanceSq = dx * dx + dz * dz;
            if (distanceSq >= radius * radius)
            {
                continue;
            }
            if (distanceSq > 1e-12f)
            {
                // Centre outside the box: move it along the separating direction until it just touches.
                const float distance = std::sqrt(distanceSq);
                const float push = (radius - distance) / distance;
                feet.x += dx * push;
                feet.z += dz * push;
            }
            else
            {
                // Centre inside the box: leave through the nearest face.
                const float toMinX = feet.x - wall.min.x + radius;
                const float toMaxX = wall.max.x - feet.x + radius;
                const float toMinZ = feet.z - wall.min.z + radius;
                const float toMaxZ = wall.max.z - feet.z + radius;
                const float best = std::min({toMinX, toMaxX, toMinZ, toMaxZ});
                if (best == toMinX)
                {
                    feet.x -= toMinX;
                }
                else if (best == toMaxX)
                {
                    feet.x += toMaxX;
                }
                else if (best == toMinZ)
                {
                    feet.z -= toMinZ;
                }
                else
                {
                    feet.z += toMaxZ;
                }
            }
        }
    }
    return feet;
}

float GroundHeight(const math::Vec3& feet, std::span<const WallBox> walls) noexcept
{
    float ground = 0.0f;
    for (const WallBox& wall : walls)
    {
        if (wall.max.y > ground && wall.max.y <= feet.y + kGroundSnap && feet.x >= wall.min.x &&
            feet.x <= wall.max.x && feet.z >= wall.min.z && feet.z <= wall.max.z)
        {
            ground = wall.max.y;
        }
    }
    return ground;
}

const RoomArea* FindRoom(const math::Vec3& feet, std::span<const RoomArea> rooms) noexcept
{
    for (const RoomArea& room : rooms)
    {
        if (feet.x >= room.min.x && feet.x <= room.max.x && feet.z >= room.min.z && feet.z <= room.max.z)
        {
            return &room;
        }
    }
    return nullptr;
}

} // namespace game
