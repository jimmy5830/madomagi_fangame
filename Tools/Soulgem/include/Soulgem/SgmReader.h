#pragma once

// Validating, zero-copy reader for cooked .sgm meshes (v2: skinned mesh + skeleton + clips).
//
//   ParseSgm(bytes)   - pure function over a memory buffer; never trusts a single header field
//   LoadSgmFile(path) - reads the file once and returns the buffer plus views into it

#include "Soulgem/SgmFormat.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace soulgem
{

enum class SgmError : std::uint8_t
{
    None,
    FileNotFound,
    ReadFailed,
    TooSmall,
    BadMagic,
    UnsupportedVersion,
    BadHeaderSize,
    BadStride,
    SizeMismatch,
    SectionOutOfRange,
    SectionMisaligned,
    IndexOutOfRange,
    SubmeshOutOfRange,
    BadSubmeshMaterial,
    BadBoneCount,
    BadBoneHierarchy,
    BadJointIndex,
    BadWeightSum,
    BadClip,
};

[[nodiscard]] std::string_view ToString(SgmError error) noexcept;

// Views into a validated buffer. Valid only while that buffer is alive and unmodified.
struct SgmView
{
    const SgmHeader* header = nullptr;
    std::span<const std::byte> fileBytes;
    std::span<const SgmVertex> vertices;
    std::span<const std::byte> indexBytes; // raw index section, u16 or u32 per IndexStride()
    std::span<const SgmSubmesh> submeshes;
    std::span<const SgmBone> bones;
    std::span<const SgmClip> clips;

    [[nodiscard]] bool Index32() const noexcept { return (header->flags & kSgmFlagIndex32) != 0; }
    [[nodiscard]] std::uint32_t IndexStride() const noexcept { return Index32() ? 4u : 2u; }
    [[nodiscard]] std::uint32_t IndexAt(std::size_t i) const noexcept;
    // Emissive factor of submesh `i` in [0, 1]; 0 for files older than v2.2, which had no such field.
    [[nodiscard]] float SubmeshEmissive(std::size_t i) const noexcept
    {
        return header->versionMinor >= 2 ? submeshes[i].emissive : 0.0f;
    }

    // Keys of clip `clip`, frame-major: keys[frame * bones.size() + bone].
    [[nodiscard]] std::span<const SgmBoneKey> ClipKeys(std::size_t clip) const noexcept;
};

// Validates every size, offset, alignment, index, submesh, bone, joint, weight and clip before handing out views.
[[nodiscard]] SgmError ParseSgm(std::span<const std::byte> bytes, SgmView& out) noexcept;

// Move-only: `view` points into `bytes`, and a moved vector keeps its heap buffer (a copy would not).
struct SgmFile
{
    SgmFile() = default;
    SgmFile(SgmFile&&) noexcept = default;
    SgmFile& operator=(SgmFile&&) noexcept = default;
    SgmFile(const SgmFile&) = delete;
    SgmFile& operator=(const SgmFile&) = delete;

    std::vector<std::byte> bytes; // operator new alignment (16 on x64) covers every struct in the file
    SgmView view;
};

[[nodiscard]] SgmError LoadSgmFile(const std::filesystem::path& path, SgmFile& out);

} // namespace soulgem
