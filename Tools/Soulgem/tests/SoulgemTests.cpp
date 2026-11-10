// Reader validation tests over hand-built .sgm buffers (no Blender needed).
// The cooked-asset round trip runs separately as the SoulgemCookedPlayer CTest when Blender is available.

#include "TestHarness.h"

#include "Soulgem/SgmReader.h"

#include <cstring>
#include <vector>

namespace
{

using namespace soulgem;

constexpr std::uint64_t Align16(std::uint64_t v) { return (v + 15) & ~std::uint64_t{15}; }

// One triangle, one submesh, u16 indices: the smallest valid file.
struct TestFile
{
    std::vector<std::byte> bytes;

    SgmHeader& Header() { return *reinterpret_cast<SgmHeader*>(bytes.data()); }
    std::uint16_t* Indices() { return reinterpret_cast<std::uint16_t*>(bytes.data() + Header().indexOffset); }
    SgmSubmesh& Submesh() { return *reinterpret_cast<SgmSubmesh*>(bytes.data() + Header().submeshOffset); }
};

TestFile MakeValidFile()
{
    const SgmVertex vertices[3] = {
        {{0, 0, 0}, {0, 0, -1}},
        {{0, 1, 0}, {0, 0, -1}},
        {{1, 1, 0}, {0, 0, -1}},
    };
    const std::uint16_t indices[3] = {0, 1, 2};

    SgmHeader header{};
    header.magic = kSgmMagic;
    header.versionMajor = kSgmVersionMajor;
    header.versionMinor = kSgmVersionMinor;
    header.headerSize = sizeof(SgmHeader);
    header.vertexCount = 3;
    header.vertexStride = sizeof(SgmVertex);
    header.indexCount = 3;
    header.submeshCount = 1;
    header.vertexOffset = Align16(sizeof(SgmHeader));
    header.indexOffset = Align16(header.vertexOffset + sizeof(vertices));
    header.submeshOffset = Align16(header.indexOffset + sizeof(indices));
    header.fileSize = header.submeshOffset + sizeof(SgmSubmesh);

    SgmSubmesh submesh{};
    submesh.indexStart = 0;
    submesh.indexCount = 3;
    submesh.baseColor[0] = submesh.baseColor[1] = submesh.baseColor[2] = submesh.baseColor[3] = 1.0f;
    std::memcpy(submesh.name, "Armor", 5);

    TestFile file;
    file.bytes.resize(static_cast<std::size_t>(header.fileSize));
    std::memcpy(file.bytes.data(), &header, sizeof(header));
    std::memcpy(file.bytes.data() + header.vertexOffset, vertices, sizeof(vertices));
    std::memcpy(file.bytes.data() + header.indexOffset, indices, sizeof(indices));
    std::memcpy(file.bytes.data() + header.submeshOffset, &submesh, sizeof(submesh));
    return file;
}

SgmError Parse(TestFile& file)
{
    SgmView view;
    return ParseSgm(file.bytes, view);
}

void TestValidFileParses()
{
    TestFile file = MakeValidFile();
    SgmView view;
    CHECK(ParseSgm(file.bytes, view) == SgmError::None);
    CHECK(view.vertices.size() == 3);
    CHECK(view.submeshes.size() == 1);
    CHECK(!view.Index32());
    CHECK(view.IndexAt(2) == 2);
    CHECK(test::Near(view.vertices[2].position[0], 1.0f));
    CHECK(std::strncmp(view.submeshes[0].name, "Armor", kSgmMaxNameLength) == 0);
}

void TestRejectsTruncatedAndForeignFiles()
{
    TestFile file = MakeValidFile();
    SgmView view;
    CHECK(ParseSgm(std::span(file.bytes).first(sizeof(SgmHeader) - 1), view) == SgmError::TooSmall);
    CHECK(view.header == nullptr); // nothing handed out on failure

    file.Header().magic = 0x46424C47; // "GLBF"
    CHECK(Parse(file) == SgmError::BadMagic);

    file = MakeValidFile();
    file.Header().versionMajor = kSgmVersionMajor + 1;
    CHECK(Parse(file) == SgmError::UnsupportedVersion);

    file = MakeValidFile();
    file.Header().vertexStride = 32;
    CHECK(Parse(file) == SgmError::BadStride);

    file = MakeValidFile();
    file.bytes.pop_back(); // header still claims the full size
    CHECK(Parse(file) == SgmError::SizeMismatch);
}

void TestRejectsSectionsPastEnd()
{
    TestFile file = MakeValidFile();
    file.Header().vertexCount = 1'000'000;
    CHECK(Parse(file) == SgmError::SectionOutOfRange);

    file = MakeValidFile();
    file.Header().indexOffset = ~std::uint64_t{0} - 8; // would wrap with naive offset + size
    CHECK(Parse(file) == SgmError::SectionOutOfRange);

    file = MakeValidFile();
    file.Header().submeshOffset += 4;
    CHECK(Parse(file) != SgmError::None);
}

void TestRejectsBadIndicesAndSubmeshes()
{
    TestFile file = MakeValidFile();
    file.Indices()[1] = 3; // one past the last vertex
    CHECK(Parse(file) == SgmError::IndexOutOfRange);

    file = MakeValidFile();
    file.Submesh().indexCount = 6;
    CHECK(Parse(file) == SgmError::SubmeshOutOfRange);

    file = MakeValidFile();
    file.Submesh().indexStart = 0xFFFFFFFFu; // start + count would wrap
    CHECK(Parse(file) == SgmError::SubmeshOutOfRange);

    file = MakeValidFile();
    file.Submesh().indexCount = 2; // not a whole triangle
    CHECK(Parse(file) == SgmError::SubmeshOutOfRange);
}

void TestMissingFile()
{
    SgmFile file;
    CHECK(LoadSgmFile("definitely_missing.sgm", file) == SgmError::FileNotFound);
}

} // namespace

int main()
{
    const test::TestCase tests[] = {
        {"ValidFileParses", TestValidFileParses},
        {"RejectsTruncatedAndForeignFiles", TestRejectsTruncatedAndForeignFiles},
        {"RejectsSectionsPastEnd", TestRejectsSectionsPastEnd},
        {"RejectsBadIndicesAndSubmeshes", TestRejectsBadIndicesAndSubmeshes},
        {"MissingFile", TestMissingFile},
    };
    return test::RunAll(tests);
}
