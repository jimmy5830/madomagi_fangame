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
