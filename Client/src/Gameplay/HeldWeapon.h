#pragma once

// A rigid prop held on a socket bone (Sayaka's sabre). Presentation only.
//
// The prop's own model (e.g. Sabre.sgm) is authored in the socket's axes around its grip, like the bow on Madoka's
// grip socket (BowRig.h), so
//     propWorld = bindRotation(socket) * T(bindHead(socket)) * palette[socket] * playerWorld.

#include "Animation/Animator.h"

#include <DirectXMath.h>

#include <string_view>

namespace client::gameplay
{

class HeldWeapon
{
public:
    // Looks the socket up in the animator's skeleton. An empty name or an unknown bone unbinds (nothing is drawn).
    bool Bind(const animation::Animator& animator, std::string_view socket);
    [[nodiscard]] bool IsBound() const noexcept { return m_bone >= 0; }

    // Once per rendered frame, after Animator::Evaluate.
    void Update(const animation::Animator& animator, DirectX::FXMMATRIX playerWorld) noexcept;
    [[nodiscard]] DirectX::XMMATRIX World() const noexcept { return DirectX::XMLoadFloat4x4(&m_world); }

private:
    int m_bone = -1;
    DirectX::XMFLOAT4X4 m_bind{}; // prop-local -> bind pose: bind rotation of the socket, then its head
    DirectX::XMFLOAT4X4 m_world{};
};

} // namespace client::gameplay
