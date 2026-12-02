#pragma once

// Skeletal animation for enemies drawn with a skinned model (EnemyModel::Monster1 / Monster2). Presentation only:
// the clip is picked from what the replicated state shows (moving -> walk, standing -> idle), never from AI
// internals.
//
//   Load(model, .sgm, idle, walk) ─ one template Animator per model (skeleton + clips), copied into its slots once
//   Update(enemies, dt) ─────────── per rendered frame: a slot per enemy id, clip by planar speed, Advance + Evaluate
//   Palette(id) ─────────────────── the bone palette for that enemy's DrawItem (empty -> drawn in the bind pose)
//
// Fixed slots per model, allocated at Load: no allocation per frame or per spawn. An enemy that leaves the list
// (killed, despawned) keeps its slot, frozen, for kReleaseSeconds so the frozen dying copy is still drawn posed.

#include "Animation/Animator.h"
#include "Common/Game/EnemyPool.h"
#include "Gameplay/Enemies/EnemyBase.h"

#include <DirectXMath.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace client::gameplay
{

class EnemyAnimations
{
public:
    static constexpr std::size_t kSlots = game::enemy::kMaxEnemies; // per model
    static constexpr float kWalkSpeed = 0.5f;      // m/s: above this an enemy plays its walk
    static constexpr float kFadeSeconds = 0.15f;   // idle <-> walk crossfade
    static constexpr float kReleaseSeconds = 1.0f; // a vanished enemy's slot is kept (frozen) this long

    // Loads a skinned model's skeleton and its two clips; false if `model` is not skinned, the file has no
    // skeleton, or it lacks either clip (that model's enemies are then drawn in the bind pose).
    [[nodiscard]] bool Load(EnemyModel model, const std::filesystem::path& file, std::string_view idleClip,
                            std::string_view walkClip);
    [[nodiscard]] bool IsLoaded(EnemyModel model) const noexcept;

    // `tickSeconds` converts one replicated step (Position - PreviousPosition) into a speed.
    void Update(std::span<const EnemyBase> enemies, float seconds, float tickSeconds);
    void Clear() noexcept;

    [[nodiscard]] std::span<const DirectX::XMFLOAT4X4> Palette(std::uint32_t enemyId) const noexcept;

private:
    struct Slot
    {
        bool active = false;
        std::uint32_t enemyId = 0;
        bool walking = false;
        float unseenSeconds = 0.0f;
        animation::Animator animator;
    };

    struct Pool
    {
        EnemyModel model = EnemyModel::Cube;
        bool loaded = false;
        std::string idleClip;
        std::string walkClip;
        std::array<Slot, kSlots> slots{};
    };

    [[nodiscard]] Pool* FindPool(EnemyModel model) noexcept;
    [[nodiscard]] const Pool* FindPool(EnemyModel model) const noexcept;
    static void UpdatePool(Pool& pool, std::span<const EnemyBase> enemies, float dt, float tickSeconds);

    std::array<Pool, 2> m_pools{{{EnemyModel::Monster1}, {EnemyModel::Monster2}}};
};

} // namespace client::gameplay
