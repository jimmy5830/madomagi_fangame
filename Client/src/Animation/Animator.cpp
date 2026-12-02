#include "Animation/Animator.h"

#include "Soulgem/SgmReader.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace client::animation
{

using namespace DirectX;

namespace
{

constexpr float kSampleRate = static_cast<float>(soulgem::kSgmClipSampleRate);

[[nodiscard]] XMFLOAT4X4 Identity() noexcept
{
    XMFLOAT4X4 m;
    XMStoreFloat4x4(&m, XMMatrixIdentity());
    return m;
}

[[nodiscard]] float FadeRate(float fadeSeconds) noexcept
{
    return fadeSeconds > 0.0f ? 1.0f / fadeSeconds : std::numeric_limits<float>::infinity();
}

} // namespace

bool Animator::Load(const std::filesystem::path& file)
{
    *this = Animator{};

    soulgem::SgmFile sgm;
    if (soulgem::LoadSgmFile(file, sgm) != soulgem::SgmError::None)
    {
        return false;
    }
    const soulgem::SgmView& view = sgm.view;
    if (view.bones.empty())
    {
        return false;
    }

    m_bones.reserve(view.bones.size());
    for (const soulgem::SgmBone& bone : view.bones)
    {
        Bone out{};
        out.name.assign(bone.name, strnlen(bone.name, soulgem::kSgmMaxBoneNameLength));
        out.parent = bone.parentIndex;
        std::memcpy(&out.inverseBind, bone.inverseBind, sizeof(out.inverseBind));
        std::memcpy(&out.bindHead, bone.bindHead, sizeof(out.bindHead));
        m_bones.push_back(std::move(out));
    }

    m_clips.reserve(view.clips.size());
    for (std::size_t c = 0; c < view.clips.size(); ++c)
    {
        const soulgem::SgmClip& source = view.clips[c];
        Clip clip;
        clip.name.assign(source.name, strnlen(source.name, soulgem::kSgmMaxBoneNameLength));
        clip.loop = (source.flags & soulgem::kSgmClipFlagLoop) != 0;
        clip.frameCount = source.frameCount;
        const std::span<const soulgem::SgmBoneKey> keys = view.ClipKeys(c);
        clip.keys.reserve(keys.size());
        for (const soulgem::SgmBoneKey& key : keys)
        {
            Key out{};
            std::memcpy(&out.translation, key.translation, sizeof(out.translation));
            std::memcpy(&out.rotation, key.rotation, sizeof(out.rotation));
            clip.keys.push_back(out);
        }
        m_clips.push_back(std::move(clip));
    }

    m_palette.assign(m_bones.size(), Identity());
    m_global.resize(m_bones.size());
    m_upperMask.assign(m_bones.size(), 0.0f);
    Play("M_Idle", 0.0f); // the default pose until gameplay asks for something else
    return true;
}

int Animator::FindClip(std::string_view name) const noexcept
{
    for (std::size_t i = 0; i < m_clips.size(); ++i)
    {
        if (m_clips[i].name == name)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int Animator::FindBone(std::string_view name) const noexcept
{
    for (std::size_t i = 0; i < m_bones.size(); ++i)
    {
        if (m_bones[i].name == name)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

XMFLOAT3 Animator::BindHead(int bone) const noexcept
{
    return bone >= 0 && static_cast<std::size_t>(bone) < m_bones.size() ? m_bones[static_cast<std::size_t>(bone)].bindHead
                                                                        : XMFLOAT3{0.0f, 0.0f, 0.0f};
}

XMMATRIX Animator::BindRotation(int bone) const noexcept
{
    if (bone < 0 || static_cast<std::size_t>(bone) >= m_bones.size())
    {
        return XMMatrixIdentity();
    }
    // The bind global is the inverse of the inverse bind; keep only its rotation.
    XMMATRIX bind = XMMatrixInverse(nullptr, XMLoadFloat4x4(&m_bones[static_cast<std::size_t>(bone)].inverseBind));
    bind.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    return bind;
}

void Animator::StartClip(Layer& layer, int clip, float fadeSeconds) noexcept
{
    if (clip == layer.to.clip)
    {
        return;
    }
    if (layer.to.clip < 0)
    {
        layer = {}; // first clip: nothing to blend from
        layer.to = {clip, 0.0f};
        return;
    }
    layer.from = layer.to;
    layer.to = {clip, 0.0f};
    layer.blend = fadeSeconds > 0.0f ? 0.0f : 1.0f;
    layer.fadeSeconds = fadeSeconds;
    if (layer.blend >= 1.0f)
    {
        layer.from = {};
    }
}

bool Animator::Play(std::string_view clipName, float fadeSeconds)
{
    const int clip = FindClip(clipName);
    if (clip < 0)
    {
        return false;
    }
    StartClip(m_base, clip, fadeSeconds);
    return true;
}

std::size_t Animator::SetUpperBodyMask(std::span<const std::string_view> roots)
{
    std::size_t count = 0;
    for (std::size_t i = 0; i < m_bones.size(); ++i)
    {
        // Parents come before children, so a parent's mask is final when its children are visited.
        const bool root = std::ranges::find(roots, std::string_view(m_bones[i].name)) != roots.end();
        const std::int32_t parent = m_bones[i].parent;
        const bool inherited = parent >= 0 && m_upperMask[static_cast<std::size_t>(parent)] > 0.0f;
        m_upperMask[i] = root || inherited ? 1.0f : 0.0f;
        count += m_upperMask[i] > 0.0f ? 1u : 0u;
    }
    return count;
}

bool Animator::PlayUpper(std::string_view clipName, float fadeSeconds, bool restart)
{
    const int clip = FindClip(clipName);
    if (clip < 0)
    {
        return false;
    }
    if (m_upperWeight <= 0.0f)
    {
        m_upper = {}; // the layer was off: start clean and let the layer weight do the fade
        m_upper.to = {clip, 0.0f};
    }
    else if (restart && clip == m_upper.to.clip)
    {
        m_upper.from = m_upper.to; // the same clip again: crossfade from where it is to its first frame
        m_upper.to = {clip, 0.0f};
        m_upper.blend = fadeSeconds > 0.0f ? 0.0f : 1.0f;
        m_upper.fadeSeconds = fadeSeconds;
        if (m_upper.blend >= 1.0f)
        {
            m_upper.from = {};
        }
    }
    else
    {
        StartClip(m_upper, clip, fadeSeconds); // already visible: crossfade clip to clip
    }
    m_upperTarget = 1.0f;
    m_upperRate = FadeRate(fadeSeconds);
    return true;
}

void Animator::StopUpper(float fadeSeconds) noexcept
{
    if (m_upperTarget == 0.0f)
    {
        return;
    }
    m_upperTarget = 0.0f;
    m_upperRate = FadeRate(fadeSeconds);
}

void Animator::AdvanceLayer(Layer& layer, float dt) noexcept
{
    if (layer.to.clip < 0)
    {
        return;
    }
    layer.to.time += dt;
    if (layer.from.clip >= 0)
    {
        layer.from.time += dt;
        layer.blend = layer.fadeSeconds > 0.0f ? std::min(1.0f, layer.blend + dt / layer.fadeSeconds) : 1.0f;
        if (layer.blend >= 1.0f)
        {
            layer.from = {}; // the blend finished: only the target clip contributes from now on
        }
    }
}

void Animator::Advance(float dt)
{
    AdvanceLayer(m_base, dt);
    AdvanceLayer(m_upper, dt);

    const float step = std::isinf(m_upperRate) ? 1.0f : m_upperRate * dt;
    m_upperWeight = m_upperWeight < m_upperTarget ? std::min(m_upperTarget, m_upperWeight + step)
                                                  : std::max(m_upperTarget, m_upperWeight - step);
    if (m_upperWeight <= 0.0f && m_upperTarget <= 0.0f)
    {
        m_upper = {}; // faded out completely
    }
}

Animator::Pose Animator::SampleTrack(const Track& track, std::size_t bone) const noexcept
{
    const Clip& clip = m_clips[static_cast<std::size_t>(track.clip)];
    float frame = track.time * kSampleRate;
    if (clip.loop)
    {
        frame = std::fmod(frame, static_cast<float>(clip.frameCount));
    }
    else
    {
        frame = std::clamp(frame, 0.0f, static_cast<float>(clip.frameCount - 1));
    }

    const auto frame0 = static_cast<std::uint32_t>(std::floor(frame));
    const float t = frame - static_cast<float>(frame0);
    const std::uint32_t frame1 = clip.loop ? (frame0 + 1) % clip.frameCount
                                           : std::min(frame0 + 1, clip.frameCount - 1);
    const std::size_t boneCount = m_bones.size();
    const Key& a = clip.keys[frame0 * boneCount + bone];
    const Key& b = clip.keys[frame1 * boneCount + bone];

    Pose pose;
    pose.translation = XMVectorLerp(XMLoadFloat3(&a.translation), XMLoadFloat3(&b.translation), t);
    pose.rotation = XMQuaternionSlerp(XMLoadFloat4(&a.rotation), XMLoadFloat4(&b.rotation), t);
    return pose;
}

Animator::Pose Animator::SampleLayer(const Layer& layer, std::size_t bone) const noexcept
{
    Pose pose = SampleTrack(layer.to, bone);
    if (layer.from.clip >= 0)
    {
        const Pose from = SampleTrack(layer.from, bone);
        pose.translation = XMVectorLerp(from.translation, pose.translation, layer.blend);
        pose.rotation = XMQuaternionSlerp(from.rotation, pose.rotation, layer.blend);
    }
    return pose;
}

void Animator::Evaluate()
{
    if (!IsValid())
    {
        return;
    }
    if (m_base.to.clip < 0)
    {
        std::fill(m_palette.begin(), m_palette.end(), Identity());
        return;
    }

    const bool upperActive = m_upper.to.clip >= 0 && m_upperWeight > 0.0f;
    for (std::size_t i = 0; i < m_bones.size(); ++i)
    {
        Pose pose = SampleLayer(m_base, i);
        const float weight = upperActive ? m_upperWeight * m_upperMask[i] : 0.0f;
        if (weight > 0.0f)
        {
            const Pose upper = SampleLayer(m_upper, i);
            pose.translation = XMVectorLerp(pose.translation, upper.translation, weight);
            pose.rotation = XMQuaternionSlerp(pose.rotation, upper.rotation, weight);
        }

        // Same composition as the cook: rotation first, then the translation relative to the parent.
        const XMMATRIX local = XMMatrixRotationQuaternion(pose.rotation) * XMMatrixTranslationFromVector(pose.translation);
        const std::int32_t parent = m_bones[i].parent;
        m_global[i] = parent < 0 ? local : local * m_global[static_cast<std::size_t>(parent)];

        XMFLOAT4X4 skin;
        XMStoreFloat4x4(&skin, XMLoadFloat4x4(&m_bones[i].inverseBind) * m_global[i]);
        m_palette[i] = skin;
    }
}

} // namespace client::animation
