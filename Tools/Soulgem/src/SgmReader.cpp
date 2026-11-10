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

    const std::uint64_t fileSize = bytes.size();
    const std::uint64_t indexStride = (header->flags & kSgmFlagIndex32) != 0 ? 4 : 2;
    const std::uint64_t vertexBytes = std::uint64_t{header->vertexCount} * sizeof(SgmVertex);
    const std::uint64_t indexBytes = std::uint64_t{header->indexCount} * indexStride;
    const std::uint64_t submeshBytes = std::uint64_t{header->submeshCount} * sizeof(SgmSubmesh);

    if (!SectionInRange(header->vertexOffset, vertexBytes, fileSize) ||
        !SectionInRange(header->indexOffset, indexBytes, fileSize) ||
        !SectionInRange(header->submeshOffset, submeshBytes, fileSize))
    {
        return SgmError::SectionOutOfRange;
    }
    if (header->vertexOffset % kSgmSectionAlignment != 0 || header->indexOffset % kSgmSectionAlignment != 0 ||
        header->submeshOffset % kSgmSectionAlignment != 0 || header->vertexOffset < header->headerSize)
    {
        return SgmError::SectionMisaligned;
    }

    SgmView view;
    view.header = header;
    view.vertices = {reinterpret_cast<const SgmVertex*>(bytes.data() + header->vertexOffset), header->vertexCount};
    view.indexBytes = bytes.subspan(header->indexOffset, indexBytes);
    view.submeshes = {reinterpret_cast<const SgmSubmesh*>(bytes.data() + header->submeshOffset),
                      header->submeshCount};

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
