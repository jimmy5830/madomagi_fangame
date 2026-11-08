#include "TestHarness.h"

#include "Common/Game/CombatClass.h"
#include "Game/Combat/HitValidator.h"

#include <algorithm>
#include <array>

namespace
{

using math::Vec3;
using server::combat::TargetView;

TargetView MakeTarget(std::uint32_t id, const Vec3& feet)
{
    return {id, feet, game::MakeCharacterCapsule(feet)};
}

void TestArrowPicksEarliestTarget()
{
    const std::array targets{
        MakeTarget(1, {0, 0, 0}),  // shooter
        MakeTarget(2, {0, 0, 30}), // far
        MakeTarget(3, {0, 0, 12}), // near -> must win
        MakeTarget(4, {5, 0, 12}), // off the line
    };

    const auto hit = server::combat::ValidateArrow(1, {0, 0, 0}, {0, 0, 1}, targets);
    CHECK(hit.has_value());
    CHECK(hit && hit->targetId == 3);
    CHECK(hit && test::Near(hit->impactPosition.z, 12.0f - 0.5f));
}

void TestArrowRejectsBadAimAndRange()
{
    const std::array targets{MakeTarget(1, {0, 0, 0}), MakeTarget(2, {0, 0, 100})};
    CHECK(!server::combat::ValidateArrow(1, {0, 0, 0}, {0, 0, 0}, targets)); // zero aim vector
    CHECK(!server::combat::ValidateArrow(1, {0, 0, 0}, {0, 0, 1}, targets)); // beyond kMaxRange
}

void TestSlashHitsArcOnly()
{
    const std::array targets{
        MakeTarget(1, {0, 0, 0}),     // attacker
        MakeTarget(2, {0, 0, 1.5f}),  // straight ahead
        MakeTarget(3, {1.3f, 0, 1.0f}), // inside the swing arc (yaw +~52 deg)
        MakeTarget(4, {0, 0, -2.0f}), // behind
        MakeTarget(5, {0, 0, 6.0f}),  // too far
    };

    std::array<std::uint32_t, 8> hits{};
    const std::size_t count = server::combat::ValidateSlash(1, {0, 0, 0}, 0.0f, targets, hits);
    const std::span result(hits.data(), count);

    const auto has = [&](std::uint32_t id) { return std::ranges::find(result, id) != result.end(); };
    CHECK(count == 2);
    CHECK(has(2) && has(3));
    CHECK(!has(1) && !has(4) && !has(5));
}

void TestChainLightningJumpsNearestUpToFive()
{
    // Targets in a line 5 m apart (< kChainRadius 8 m), plus one isolated far away.
    std::array<TargetView, 9> targets{};
    targets[0] = MakeTarget(100, {0, 0, -3}); // attacker
    for (std::uint32_t i = 1; i <= 7; ++i)
    {
        targets[i] = MakeTarget(i, {0, 0, static_cast<float>((i - 1) * 5)});
    }
    targets[8] = MakeTarget(50, {100, 0, 0});

    std::array<std::uint32_t, game::LightningSwordsmanTuning::kMaxChainTargets> chain{};
    const std::size_t count = server::combat::ResolveChainLightning(100, 1, targets, chain);

    CHECK(count == 5);
    CHECK(chain[0] == 2 && chain[1] == 3 && chain[2] == 4 && chain[3] == 5 && chain[4] == 6);
}

void TestChainStopsWhenIsolated()
{
    const std::array targets{MakeTarget(100, {0, 0, -3}), MakeTarget(1, {0, 0, 0}), MakeTarget(2, {50, 0, 0})};
    std::array<std::uint32_t, 5> chain{};
    CHECK(server::combat::ResolveChainLightning(100, 1, targets, chain) == 0);
}

} // namespace

int main()
{
    const test::TestCase tests[] = {
        {"ArrowPicksEarliestTarget", TestArrowPicksEarliestTarget},
        {"ArrowRejectsBadAimAndRange", TestArrowRejectsBadAimAndRange},
        {"SlashHitsArcOnly", TestSlashHitsArcOnly},
        {"ChainLightningJumpsNearestUpToFive", TestChainLightningJumpsNearestUpToFive},
        {"ChainStopsWhenIsolated", TestChainStopsWhenIsolated},
    };
    return test::RunAll(tests);
}
