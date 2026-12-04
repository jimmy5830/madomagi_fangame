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
//          A map without torches (DungeonTest3) has its stairs open from the start.
//   gate   the map's own dimension gates (MapDefinition::portals: the Test spawn's), veil always lit and pulsing;
//          SetPortalFlare makes it blaze as Madoka steps out of it (MapTransitionCutscene::VeilFlare).
//   exit   the map's exit gates (MapDefinition::exitGates: DungeonTest2's upper floor): veil dim while the puzzle is
//          unsolved; every torch burning, it flares (sparks off its face) and pulses, and after kExitDelay walking into
//          it = GateReached (main.cpp starts the exit cutscene through it).
//   darts  the map's dart gallery (game::DartGallery, followed from the room every tick by SyncDarts): while it runs,
//          five dartboards (red / white rings, drawn from spheres) fly where DartPositionAt puts them; a musket ball
//          landing on one (BreakDart) bursts it in yellow sparks. With the gallery cleared and every board seen to
//          break, the gated torches rise out of the floor (a spark burst each) and can be lit like the others.
//
// Drawn from TorchStand / TorchFlame (Torch.blend), Upstair / UpstairGlow / UpstairSeal (Upstair.blend) and
// PortalFrame / PortalVeil (Portal.blend, on the stair's landing too), cooked by Tools/Soulgem/Assets/dungeon/*.py;
// a missing torch or stair model falls back to a cube / sphere of the same size, a missing gate is not drawn.
// Fixed arrays sized by TorchPuzzle::kMaxTorches, no allocation. Stepped per rendered frame, like the sparks.

#include "Common/Game/DartGallery.h"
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

    // The map's torches (all cold), stairs (sealed, or open on a map without torches) and gates.
    void Load(const game::MapDefinition& map) noexcept;

    // An arrow reached torch `index`: light it with the flare (and a spark burst). Already burning = sparks only.
    void Ignite(std::size_t index, HitSparkEffects& sparks) noexcept;
    // Adopts the room's whole lit mask at once, without flares (a joiner's state sync).
    void SetLitMask(std::uint8_t mask) noexcept;

    // Follows the room's dart gallery (state and clock; the broken boards shown are this side's own, BreakDart).
    // Once it is cleared and every board shown broken, the gated torches appear (sparks).
    void SyncDarts(const game::DartGallery& room, HitSparkEffects& sparks) noexcept;
    // A musket ball reached board `index`: it bursts (yellow sparks) and is gone.
    void BreakDart(std::size_t index, HitSparkEffects& sparks) noexcept;
    // Where board `index` is now (for its spark), and whether it is drawn.
    [[nodiscard]] math::Vec3 DartPosition(std::size_t index) const noexcept { return m_darts.Position(index); }
    [[nodiscard]] bool DartShown(std::size_t index) const noexcept;
    [[nodiscard]] const game::DartGallery& Darts() const noexcept { return m_darts; }
    [[nodiscard]] std::size_t DartsBroken() const noexcept;
    // Torch `index` is up (not a gated one still waiting), as shown.
    [[nodiscard]] bool TorchShown(std::size_t index) const noexcept { return m_puzzle.IsPresent(index); }

    // 0..1 extra glow on the map's first gate (its arrival gate), set every frame from the cutscene.
    void SetPortalFlare(float flare) noexcept { m_portalFlare = flare; }

    // Advances the flares and the seal; the moment every torch burns, the seal shatters (sparks along it).
    void Update(float seconds, HitSparkEffects& sparks) noexcept;

    void AppendDraws(const renderer::SceneRenderer& scene, float seconds, std::vector<renderer::DrawItem>& out) const;
    void AppendBeams(float seconds, std::span<renderer::Beam> out, std::size_t& count) const noexcept;

    // The stair whose exit pad `feet` stands on, once it is open (the puzzle solved kExitDelay ago).
    [[nodiscard]] const game::StairSpot* ExitReached(const math::Vec3& feet) const noexcept;
    // The exit gate whose opening `feet` stands in, once it is open (likewise).
    [[nodiscard]] const game::ExitGateSpot* GateReached(const math::Vec3& feet) const noexcept;
    [[nodiscard]] bool HasExit() const noexcept { return m_stairCount > 0 || m_exitGateCount > 0; }

    [[nodiscard]] std::size_t TorchCount() const noexcept { return m_puzzle.TorchCount(); }
    [[nodiscard]] std::size_t LitCount() const noexcept { return m_puzzle.LitCount(); }
    [[nodiscard]] bool Solved() const noexcept { return m_puzzle.Solved(); }

private:
    static constexpr std::size_t kMaxStairs = 2;
    static constexpr std::size_t kMaxPortals = 2;
    static constexpr std::size_t kMaxExitGates = 2;
    static constexpr float kDartBreakSeconds = 0.25f;
    static constexpr float kRiseSeconds = 0.6f; // a gated torch rising out of the floor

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
    std::array<game::ExitGateSpot, kMaxExitGates> m_exitGates{};
    std::size_t m_exitGateCount = 0;
    game::DartGallery m_darts; // the room's state and clock; m_darts' hit mask is the boards shown broken
    std::array<float, game::DartGallery::kCount> m_dartBreakAge{}; // seconds since shown broken
    std::optional<float> m_riseAge; // seconds since the gated torches appeared
};

} // namespace client::gameplay
