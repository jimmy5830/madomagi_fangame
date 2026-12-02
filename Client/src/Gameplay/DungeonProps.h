#pragma once

// The dungeon puzzle as the client sees it: the map's torches and its exit stair (Common/Game/TorchPuzzle.h).
// The room decides which torches burn (S2C_TorchLit); this only shows it, timed to the predicted arrow.
//
//   torch  cold ── arrow lands on it (Ignite) ──▶ flare: the blue flame bursts from the coals (overshoot to 1.35x,
//                                                 white-hot) with a spark burst, then burns: flickering scale, a slow
//                                                 swirl, cyan embers rising (beams)
//   stair  sealed (frost lattice, pad and gate veil dim) ── every torch burning ──▶ the seal flashes and sinks into
//          the floor with sparks along it; the lime pad and the veil of the gate on its landing light up and pulse.
//          After kExitDelay, feet on the pad = ExitReached (main.cpp starts the exit cutscene).
//   gate   the map's own dimension gates (MapDefinition::portals: the Test spawn's), veil always lit and pulsing;
//          SetPortalFlare makes it blaze as Madoka steps out of it (MapTransitionCutscene::VeilFlare).
//
// Drawn from TorchStand / TorchFlame (Torch.blend), Upstair / UpstairGlow / UpstairSeal (Upstair.blend) and
// PortalFrame / PortalVeil (Portal.blend, on the stair's landing too), cooked by Tools/Soulgem/Assets/dungeon/*.py;
// a missing torch or stair model falls back to a cube / sphere of the same size, a missing gate is not drawn.
// Fixed arrays sized by TorchPuzzle::kMaxTorches, no allocation. Stepped per rendered frame, like the sparks.

#include "Common/Game/Map.h"
#include "Common/Game/TorchPuzzle.h"
#include "Gameplay/HitSparkEffects.h"
#include "Renderer/SceneRenderer.h"

#include <DirectXMath.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace client::gameplay
{

class DungeonProps
{
public:
    static constexpr std::size_t kEmbersPerTorch = 6;
    static constexpr std::size_t kMaxEmberBeams = game::TorchPuzzle::kMaxTorches * kEmbersPerTorch;
    static constexpr float kIgniteSeconds = 0.55f; // flare length
    static constexpr float kShatterSeconds = 0.4f; // seal flash + sink
    static constexpr float kExitDelay = 1.0f;      // the pad takes the player only once the seal is gone

    // The map's torches (all cold), stairs (sealed) and gates.
    void Load(const game::MapDefinition& map) noexcept;

    // An arrow reached torch `index`: light it with the flare (and a spark burst). Already burning = sparks only.
    void Ignite(std::size_t index, HitSparkEffects& sparks) noexcept;
    // Adopts the room's whole lit mask at once, without flares (a joiner's state sync).
    void SetLitMask(std::uint8_t mask) noexcept;

    // 0..1 extra glow on the map's first gate (its arrival gate), set every frame from the cutscene.
    void SetPortalFlare(float flare) noexcept { m_portalFlare = flare; }

    // Advances the flares and the seal; the moment every torch burns, the seal shatters (sparks along it).
    void Update(float seconds, HitSparkEffects& sparks) noexcept;

    void AppendDraws(const renderer::SceneRenderer& scene, float seconds, std::vector<renderer::DrawItem>& out) const;
    void AppendBeams(float seconds, std::span<renderer::Beam> out, std::size_t& count) const noexcept;

    // The stair whose exit pad `feet` stands on, once it is open (the puzzle solved kExitDelay ago).
    [[nodiscard]] const game::StairSpot* ExitReached(const math::Vec3& feet) const noexcept;

    [[nodiscard]] std::size_t TorchCount() const noexcept { return m_puzzle.TorchCount(); }
    [[nodiscard]] std::size_t LitCount() const noexcept { return m_puzzle.LitCount(); }
    [[nodiscard]] bool Solved() const noexcept { return m_puzzle.Solved(); }

private:
    static constexpr std::size_t kMaxStairs = 2;
    static constexpr std::size_t kMaxPortals = 2;

    void AppendGate(const DirectX::XMMATRIX& world, float veilTint, std::vector<renderer::DrawItem>& out,
                    bool frame, bool veil) const;

    game::TorchPuzzle m_puzzle; // the shown state (follows the room, delayed to the arrows)
    std::array<float, game::TorchPuzzle::kMaxTorches> m_igniteAge{}; // seconds since lit (large = settled)
    std::array<game::StairSpot, kMaxStairs> m_stairs{};
    std::size_t m_stairCount = 0;
    std::array<game::PortalSpot, kMaxPortals> m_portals{};
    std::size_t m_portalCount = 0;
    float m_portalFlare = 0.0f;
    std::optional<float> m_openAge; // seconds since the puzzle was solved
};

} // namespace client::gameplay
