#pragma once

// Plays the skeletal clips cooked into a Soulgem .sgm and produces the skinning palette for the renderer.
//
//   Advance(dt)  - clip time, once per fixed tick (deterministic, server-replayable)
//   Evaluate()   - samples and blends the layers, then builds the palette (once per rendered frame)
//
// Two layers (docs/archer.md section 4):
//
//   base  : locomotion (M_Idle / M_Walk / M_Run), crossfaded by Play, drives every bone.
//   upper : an action (M_BowDraw / M_BowHold / M_BowRelease), crossfaded by PlayUpper, overrides only the
//           masked bones (SetUpperBodyMask: chosen roots and all their descendants). The whole layer fades in
//           and out with a weight, so the legs keep walking while the arms draw the bow.
//
// Blending is per bone in local (parent-relative) space: translation lerp, rotation slerp.
// Palette entry = inverseBind * globalPose, row-vector convention, matching Basic.hlsl.

#include <DirectXMath.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace client::animation
{

class Animator
{
public:
    // Copies the skeleton and clips out of a cooked .sgm; the file buffer is not kept.
    [[nodiscard]] bool Load(const std::filesystem::path& file);

    [[nodiscard]] bool IsValid() const noexcept { return !m_bones.empty(); }
    [[nodiscard]] bool HasClip(std::string_view name) const noexcept { return FindClip(name) >= 0; }

    // Base layer: switches to `clipName`, crossfading from the current clip over `fadeSeconds`. Ignored if it is
    // already active. Returns false for an unknown clip.
    bool Play(std::string_view clipName, float fadeSeconds);

    // Upper layer. The masked bones are `roots` and all of their descendants; unknown names are skipped.
    // Returns the number of masked bones.
    std::size_t SetUpperBodyMask(std::span<const std::string_view> roots);
    // Starts (or crossfades to) `clipName` on the upper layer and fades the layer in over `fadeSeconds`.
    // A clip that is already playing keeps its time, unless `restart`: then a new instance starts from its first
    // frame, crossfading from the one still showing (a second slash while the first is fading out).
    // Returns false for an unknown clip.
    bool PlayUpper(std::string_view clipName, float fadeSeconds, bool restart = false);
    // Fades the upper layer out over `fadeSeconds`; the masked bones return to the base layer.
    void StopUpper(float fadeSeconds) noexcept;
    [[nodiscard]] float UpperWeight() const noexcept { return m_upperWeight; }

    void Advance(float dt);
    void Evaluate();

    [[nodiscard]] std::span<const DirectX::XMFLOAT4X4> Palette() const noexcept { return m_palette; }

    // Bone lookup for rigid attachments: a point p in the bind pose (engine model space, e.g. BindHead) follows
    // the bone as p * Palette()[bone] after Evaluate().
    [[nodiscard]] int FindBone(std::string_view name) const noexcept;
    [[nodiscard]] DirectX::XMFLOAT3 BindHead(int bone) const noexcept;
    // Bone rotation in the bind pose (engine model space), row-vector convention.
    [[nodiscard]] DirectX::XMMATRIX BindRotation(int bone) const noexcept;

private:
    struct Bone
    {
        std::string name;
        std::int32_t parent;
        DirectX::XMFLOAT4X4 inverseBind;
        DirectX::XMFLOAT3 bindHead;
    };

    struct Key
    {
        DirectX::XMFLOAT3 translation;
        DirectX::XMFLOAT4 rotation;
    };

    struct Clip
    {
        std::string name;
        bool loop = true;
        std::uint32_t frameCount = 1;
        std::vector<Key> keys; // frame-major: keys[frame * bones + bone]
    };

    struct Track
    {
        int clip = -1;
        float time = 0.0f; // seconds since the clip started
    };

    // One crossfading clip pair.
    struct Layer
    {
        Track from;
        Track to;
        float blend = 1.0f; // 0 = all `from`, 1 = all `to`
        float fadeSeconds = 0.0f;
    };

    struct Pose
    {
        DirectX::XMVECTOR translation;
        DirectX::XMVECTOR rotation;
    };

    [[nodiscard]] int FindClip(std::string_view name) const noexcept;
    static void StartClip(Layer& layer, int clip, float fadeSeconds) noexcept;
    static void AdvanceLayer(Layer& layer, float dt) noexcept;
    [[nodiscard]] Pose SampleTrack(const Track& track, std::size_t bone) const noexcept;
    [[nodiscard]] Pose SampleLayer(const Layer& layer, std::size_t bone) const noexcept;

    std::vector<Bone> m_bones;
    std::vector<Clip> m_clips;

    Layer m_base;
    Layer m_upper;
    std::vector<float> m_upperMask; // per bone: 1 = driven by the upper layer, 0 = base only
    float m_upperWeight = 0.0f;     // whole-layer weight, moves toward m_upperTarget at m_upperRate per second
    float m_upperTarget = 0.0f;
    float m_upperRate = 0.0f;

    std::vector<DirectX::XMMATRIX> m_global; // scratch: global pose per bone
    std::vector<DirectX::XMFLOAT4X4> m_palette;
};

} // namespace client::animation
