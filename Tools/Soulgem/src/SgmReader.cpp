#include "Soulgem/SgmReader.h"

#include <cstring>
#include <fstream>

namespace soulgem
{

namespace
{

[[nodiscard]] bool SectionInRange(std::uint64_t offset, std::uint64_t size, std::uint64_t fileSize) noexcept
{
    // Written as subtraction so a huge offset cannot wrap around.
    return offset <= fileSize && size <= fileSize - offset;
}

[[nodiscard]] bool IsAligned(std::uint64_t offset) noexcept
{
    return offset % kSgmSectionAlignment == 0;
}

} // namespace

std::string_view ToString(SgmError error) noexcept
{
    switch (error)
    {
    case SgmError::None:
        return "ok";
    case SgmError::FileNotFound:
        return "file not found";
    case SgmError::ReadFailed:
        return "read failed";
    case SgmError::TooSmall:
        return "file smaller than header";
    case SgmError::BadMagic:
        return "not a Soulgem mesh (bad magic)";
    case SgmError::UnsupportedVersion:
        return "unsupported major version";
    case SgmError::BadHeaderSize:
        return "header size field invalid";
    case SgmError::BadStride:
        return "vertex stride mismatch";
    case SgmError::SizeMismatch:
        return "fileSize field does not match the buffer";
    case SgmError::SectionOutOfRange:
        return "section extends past end of file";
    case SgmError::SectionMisaligned:
        return "section not 16-byte aligned";
    case SgmError::IndexOutOfRange:
        return "index references a missing vertex";
    case SgmError::SubmeshOutOfRange:
        return "submesh index range invalid";
    case SgmError::BadSubmeshMaterial:
        return "submesh emissive factor outside [0, 1]";
    case SgmError::BadBoneCount:
        return "bone count must be between 1 and 256";
    case SgmError::BadBoneHierarchy:
        return "bone parent must be an earlier bone or -1";
    case SgmError::BadJointIndex:
        return "vertex joint references a missing bone";
    case SgmError::BadWeightSum:
        return "vertex skin weights do not sum to 255";
    case SgmError::BadClip:
        return "clip directory entry invalid";
    }
    return "unknown error";
}

std::uint32_t SgmView::IndexAt(std::size_t i) const noexcept
{
    if (Index32())
    {
        std::uint32_t value;
        std::memcpy(&value, indexBytes.data() + i * 4, sizeof(value));
        return value;
    }
    std::uint16_t value;
    std::memcpy(&value, indexBytes.data() + i * 2, sizeof(value));
    return value;
}

std::span<const SgmBoneKey> SgmView::ClipKeys(std::size_t clip) const noexcept
{
    // ParseSgm has already proven the key range lies inside fileBytes.
    const SgmClip& c = clips[clip];
    const auto* keys = reinterpret_cast<const SgmBoneKey*>(fileBytes.data() + c.keyOffset);
    return {keys, std::size_t{c.frameCount} * c.boneCount};
}

SgmError ParseSgm(std::span<const std::byte> bytes, SgmView& out) noexcept
{
    out = {};
    if (bytes.size() < sizeof(SgmHeader))
    {
        return SgmError::TooSmall;
    }
    if (reinterpret_cast<std::uintptr_t>(bytes.data()) % alignof(SgmHeader) != 0)
    {
        return SgmError::SectionMisaligned;
    }

    const auto* header = reinterpret_cast<const SgmHeader*>(bytes.data());
    if (header->magic != kSgmMagic)
    {
        return SgmError::BadMagic;
    }
    if (header->versionMajor != kSgmVersionMajor)
    {
        return SgmError::UnsupportedVersion;
    }
    if (header->headerSize < sizeof(SgmHeader) || header->headerSize > bytes.size())
    {
        return SgmError::BadHeaderSize;
    }
    if (header->vertexStride != sizeof(SgmVertex))
    {
        return SgmError::BadStride;
    }
    if (header->fileSize != bytes.size())
    {
        return SgmError::SizeMismatch;
    }
    if (header->boneCount == 0 || header->boneCount > kSgmMaxBones)
    {
        return SgmError::BadBoneCount;
    }

    const std::uint64_t fileSize = bytes.size();
    const std::uint64_t indexStride = (header->flags & kSgmFlagIndex32) != 0 ? 4 : 2;
    const std::uint64_t vertexBytes = std::uint64_t{header->vertexCount} * sizeof(SgmVertex);
    const std::uint64_t indexBytes = std::uint64_t{header->indexCount} * indexStride;
    const std::uint64_t submeshBytes = std::uint64_t{header->submeshCount} * sizeof(SgmSubmesh);
    const std::uint64_t boneBytes = std::uint64_t{header->boneCount} * sizeof(SgmBone);
    const std::uint64_t clipBytes = std::uint64_t{header->clipCount} * sizeof(SgmClip);

    if (!SectionInRange(header->vertexOffset, vertexBytes, fileSize) ||
        !SectionInRange(header->indexOffset, indexBytes, fileSize) ||
        !SectionInRange(header->submeshOffset, submeshBytes, fileSize) ||
        !SectionInRange(header->boneOffset, boneBytes, fileSize) ||
        !SectionInRange(header->clipOffset, clipBytes, fileSize))
    {
        return SgmError::SectionOutOfRange;
    }
    if (!IsAligned(header->vertexOffset) || !IsAligned(header->indexOffset) || !IsAligned(header->submeshOffset) ||
        !IsAligned(header->boneOffset) || !IsAligned(header->clipOffset) || header->vertexOffset < header->headerSize)
    {
        return SgmError::SectionMisaligned;
    }

    SgmView view;
    view.header = header;
    view.fileBytes = bytes;
    view.vertices = {reinterpret_cast<const SgmVertex*>(bytes.data() + header->vertexOffset), header->vertexCount};
    view.indexBytes = bytes.subspan(header->indexOffset, indexBytes);
    view.submeshes = {reinterpret_cast<const SgmSubmesh*>(bytes.data() + header->submeshOffset),
                      header->submeshCount};
    view.bones = {reinterpret_cast<const SgmBone*>(bytes.data() + header->boneOffset), header->boneCount};
    view.clips = {reinterpret_cast<const SgmClip*>(bytes.data() + header->clipOffset), header->clipCount};

    // Skeleton: parents must come earlier, so the runtime can build global transforms in one pass.
    for (std::size_t i = 0; i < view.bones.size(); ++i)
    {
        const std::int32_t parent = view.bones[i].parentIndex;
        if (parent < -1 || parent >= static_cast<std::int32_t>(i))
        {
            return SgmError::BadBoneHierarchy;
        }
    }

    // Clips: every key block must lie inside the file and match the skeleton.
    for (const SgmClip& clip : view.clips)
    {
        if (clip.frameCount == 0 || clip.boneCount != header->boneCount || clip.sampleRate != kSgmClipSampleRate)
        {
            return SgmError::BadClip;
        }
        if (!IsAligned(clip.keyOffset))
        {
            return SgmError::SectionMisaligned;
        }
        const std::uint64_t keyBytes =
            std::uint64_t{clip.frameCount} * clip.boneCount * sizeof(SgmBoneKey); // at most ~2^40, no overflow
        if (!SectionInRange(clip.keyOffset, keyBytes, fileSize))
        {
            return SgmError::SectionOutOfRange;
        }
    }

    // Indices go straight into a GPU index buffer; an out-of-range one would read past the vertex buffer.
    for (std::size_t i = 0; i < header->indexCount; ++i)
    {
        if (view.IndexAt(i) >= header->vertexCount)
        {
            return SgmError::IndexOutOfRange;
        }
    }
    for (const SgmSubmesh& submesh : view.submeshes)
    {
        if (submesh.indexCount % 3 != 0 || submesh.indexStart > header->indexCount ||
            submesh.indexCount > header->indexCount - submesh.indexStart)
        {
            return SgmError::SubmeshOutOfRange;
        }
        // v2.2+: the emissive factor must be a real blend weight (rejects NaN as well).
        if (header->versionMinor >= 2 && !(submesh.emissive >= 0.0f && submesh.emissive <= 1.0f))
        {
            return SgmError::BadSubmeshMaterial;
        }
    }

    // Skinning: joints index the palette, and weights must form a full partition of unity.
    for (const SgmVertex& vertex : view.vertices)
    {
        unsigned weightSum = 0;
        for (int k = 0; k < 4; ++k)
        {
            if (vertex.joints[k] >= header->boneCount)
            {
                return SgmError::BadJointIndex;
            }
            weightSum += vertex.weights[k];
        }
        if (weightSum != kSgmWeightSum)
        {
            return SgmError::BadWeightSum;
        }
    }

    out = view;
    return SgmError::None;
}

SgmError LoadSgmFile(const std::filesystem::path& path, SgmFile& out)
{
    out = {};
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
    {
        return SgmError::FileNotFound;
    }
    const std::streamoff size = file.tellg();
    if (size < 0)
    {
        return SgmError::ReadFailed;
    }
    out.bytes.resize(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(out.bytes.data()), size))
    {
        out.bytes.clear();
        return SgmError::ReadFailed;
    }
    return ParseSgm(out.bytes, out.view);
}

} // namespace soulgem
