#include "Gameplay/HeldWeapon.h"

#include <cstddef>
#include <span>

namespace client::gameplay
{

using namespace DirectX;

bool HeldWeapon::Bind(const animation::Animator& animator, std::string_view socket)
{
    m_bone = socket.empty() ? -1 : animator.FindBone(socket);
    if (!IsBound())
    {
        return false;
    }
    const XMFLOAT3 head = animator.BindHead(m_bone);
    XMStoreFloat4x4(&m_bind, animator.BindRotation(m_bone) * XMMatrixTranslation(head.x, head.y, head.z));
    XMStoreFloat4x4(&m_world, XMMatrixIdentity());
    return true;
}

void HeldWeapon::Update(const animation::Animator& animator, FXMMATRIX playerWorld) noexcept
{
    const std::span<const XMFLOAT4X4> palette = animator.Palette();
    if (!IsBound() || static_cast<std::size_t>(m_bone) >= palette.size())
    {
        return;
    }
    const XMMATRIX socket = XMLoadFloat4x4(&palette[static_cast<std::size_t>(m_bone)]);
    XMStoreFloat4x4(&m_world, XMLoadFloat4x4(&m_bind) * socket * playerWorld);
}

} // namespace client::gameplay
