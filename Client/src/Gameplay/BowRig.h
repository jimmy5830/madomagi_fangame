#pragma once

// Visual side of the held bow (docs/archer.md section 5): where the bow, its string and the nocked arrow are this
// frame. Presentation only; it decides nothing about hits.
//
//   bow     : rigid on the grip socket bone. Bow-local space is Bow.sgm's model space, which is authored in the
//             socket's own axes, so   bowWorld = bindRotation(grip) * T(bindHead(grip)) * palette[grip] * player.
//   string  : two beams, top tip -> string centre -> bottom tip. While drawing, the centre is the nock socket
//             in the string hand; after the release it springs back to the straight rest line and rings out
//             (an underdamped spring in bow-local space, stepped per rendered frame).
//   arrow   : while nocked, its tail sits on the string centre and it points at the arrow rest on the bow.
//
// The numbers in BowGeometry mirror Tools/Soulgem/Assets/bow/author_bow_model.py (engine axes: +Z = the arrow's
// flight direction, +Y up). Change both together.

#include "Animation/Animator.h"
#include "Gameplay/Characters/CharacterBase.h"
#include "Renderer/SceneRenderer.h"

#include <DirectXMath.h>

#include <span>

namespace client::gameplay
{

struct BowGeometry
{
    static constexpr DirectX::XMFLOAT3 kTopTip{0.0f, 0.65f, -0.17f};    // LIMB_TIP_Z, BRACE
    static constexpr DirectX::XMFLOAT3 kBottomTip{0.0f, -0.65f, -0.17f};
    static constexpr DirectX::XMFLOAT3 kStringRest{0.0f, 0.0f, -0.17f}; // string centre at brace height
    static constexpr DirectX::XMFLOAT3 kArrowRest{0.0f, 0.04f, 0.0f};   // where the shaft lies on the riser
    static constexpr float kArrowLength = 0.70f;                         // ARROW_LENGTH; pivot = shaft centre
    static constexpr float kStringRadius = 0.0022f;
    static constexpr DirectX::XMFLOAT4 kStringColor{0.92f, 0.97f, 1.0f, 1.0f};
};

// How a released arrow is drawn in flight. The nocked arrow keeps its authored size in the hand; once released it
// grows to kScale over its first kGrowDistance metres (no pop at the bow) so it reads at gameplay camera distances,
// and drags a glowing frost trail.
//
// Size guard: the drawn length must stay within [kMinLength, kMaxLength] (the player is 1.76 m tall; below the
// minimum a 60 m/s arrow is a flicker, above the maximum it reads as a spear). A scale that breaks the bounds is
// cancelled: the arrow flies at its authored size (ValidatedFlightScale). The compile-time check below covers the
// authored numbers; main.cpp repeats it at load time against the cooked Arrow.sgm, whose length may differ.
struct ArrowFlightLook
{
    static constexpr float kScale = 1.8f;
    static constexpr float kGrowDistance = 2.0f; // m
    static constexpr float kMinLength = 0.9f;    // m, drawn length
    static constexpr float kMaxLength = 1.5f;    // m, drawn length

    // Trail: three tapering emissive segments behind the tail, at most kTrailLength long (shorter just after the
    // release), fading out while a hit arrow lingers at the impact.
    static constexpr float kTrailLength = 3.2f; // m
    static constexpr float kTrailSplit[4] = {0.0f, 0.25f, 0.6f, 1.0f}; // segment bounds, fraction of the trail
    static constexpr float kTrailRadius[3] = {0.020f, 0.013f, 0.007f};
    static constexpr DirectX::XMFLOAT4 kTrailColor[3] = {
        {0xE6 / 255.0f, 0xF7 / 255.0f, 1.0f, 1.0f},          // #E6F7FF white-hot next to the arrow
        {0x8F / 255.0f, 0xD3 / 255.0f, 1.0f, 1.0f},          // #8FD3FF
        {0x3F / 255.0f, 0xA9 / 255.0f, 1.0f, 1.0f}};         // #3FA9FF
};

// `requested` when an arrow of authored length `meshLength` stays within the ArrowFlightLook bounds at that scale,
// otherwise 1 (the enlargement is cancelled).
[[nodiscard]] constexpr float ValidatedFlightScale(float meshLength, float requested) noexcept
{
    const float drawn = meshLength * requested;
    return requested > 0.0f && drawn >= ArrowFlightLook::kMinLength && drawn <= ArrowFlightLook::kMaxLength
               ? requested
               : 1.0f;
}
static_assert(ValidatedFlightScale(BowGeometry::kArrowLength, ArrowFlightLook::kScale) == ArrowFlightLook::kScale,
              "ArrowFlightLook::kScale makes the flying arrow too big or too small (see kMinLength / kMaxLength)");
static_assert(ValidatedFlightScale(BowGeometry::kArrowLength, 4.0f) == 1.0f &&
                  ValidatedFlightScale(BowGeometry::kArrowLength, 1.1f) == 1.0f,
              "the size guard must cancel a spear-sized or barely-enlarged arrow");

// Scale to draw a flying arrow with after `travelled` metres: from 1 at the bow up to `flightScale`.
[[nodiscard]] float FlightArrowScale(float travelled, float flightScale) noexcept;

// Appends the trail of one flying arrow. `centre` is the drawn shaft centre (interpolated), `direction` unit,
// `travelled` the distance flown, `drawnLength` the drawn arrow length, `fade` 1..0 (a lingering hit fades it).
void AppendArrowTrail(DirectX::FXMVECTOR centre, DirectX::FXMVECTOR direction, float travelled, float drawnLength,
                      float fade, std::span<renderer::Beam> out, std::size_t& count) noexcept;

class BowRig
{
public:
    // Finds the character's socket bones in the animator's skeleton. False = no bow (no sockets or no skeleton).
    bool Bind(const animation::Animator& animator, const BowSockets& sockets);
    [[nodiscard]] bool IsBound() const noexcept { return m_gripBone >= 0 && m_nockBone >= 0; }

    // Once per rendered frame, after Animator::Evaluate. `playerWorld` is the player's model matrix; `drawing` is
    // true while the string hand holds the string (FrostArcher::IsArrowNocked).
    void Update(const animation::Animator& animator, DirectX::FXMMATRIX playerWorld, bool drawing, float frameSeconds);

    [[nodiscard]] DirectX::XMMATRIX BowWorld() const noexcept { return DirectX::XMLoadFloat4x4(&m_bowWorld); }
    [[nodiscard]] bool IsArrowNocked() const noexcept { return m_drawing; }
    // Model matrix of the nocked arrow (shaft centre, +Z toward the arrow rest). Meaningful while nocked.
    [[nodiscard]] DirectX::XMMATRIX NockedArrowWorld() const noexcept;
    // Where a released arrow starts: the nocked arrow's centre, as of the last Update.
    [[nodiscard]] DirectX::XMFLOAT3 ArrowLaunchPoint() const noexcept;

    // The two string segments, in world space.
    void AppendStringBeams(std::span<renderer::Beam> out, std::size_t& count) const noexcept;

private:
    [[nodiscard]] DirectX::XMVECTOR BowPoint(const DirectX::XMFLOAT3& local) const noexcept;
    [[nodiscard]] DirectX::XMVECTOR StringCentreWorld() const noexcept;

    int m_gripBone = -1;
    int m_nockBone = -1;
    DirectX::XMFLOAT4X4 m_gripBind{}; // bow-local -> bind pose: bind rotation of the grip, then its head
    DirectX::XMFLOAT3 m_nockBind{};   // nock socket head in the bind pose

    DirectX::XMFLOAT4X4 m_bowWorld{};
    DirectX::XMFLOAT3 m_nockWorld{};
    bool m_drawing = false;

    // String centre in bow-local space and its velocity (spring state after a release).
    DirectX::XMFLOAT3 m_string{BowGeometry::kStringRest};
    DirectX::XMFLOAT3 m_stringVelocity{0.0f, 0.0f, 0.0f};
};

// Model matrix for an arrow whose shaft centre is `centre` and which points along `direction` (unit).
[[nodiscard]] DirectX::XMMATRIX ArrowWorld(DirectX::FXMVECTOR centre, DirectX::FXMVECTOR direction) noexcept;

} // namespace client::gameplay
