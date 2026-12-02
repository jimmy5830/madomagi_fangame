// Reader validation tests over hand-built v2 .sgm buffers (no Blender needed).
// The cooked-asset round trip runs separately as the SoulgemCookedPlayer CTest when Blender is available.

#include "TestHarness.h"

#include "Soulgem/SgmReader.h"

#include <cstring>
#include <limits>
#include <vector>

namespace
{

using namespace soulgem;

constexpr std::uint64_t Align16(std::uint64_t v) { return (v + 15) & ~std::uint64_t{15}; }

// One triangle, one submesh, one bone, one two-frame clip: the smallest valid skinned file.
struct TestFile
{
    std::vector<std::byte> bytes;

    SgmHeader& Header() { return *reinterpret_cast<SgmHeader*>(bytes.data()); }
    SgmVertex* Vertices() { return reinterpret_cast<SgmVertex*>(bytes.data() + Header().vertexOffset); }
    std::uint16_t* Indices() { return reinterpret_cast<std::uint16_t*>(bytes.data() + Header().indexOffset); }
    SgmSubmesh& Submesh() { return *reinterpret_cast<SgmSubmesh*>(bytes.data() + Header().submeshOffset); }
    SgmBone& Bone() { return *reinterpret_cast<SgmBone*>(bytes.data() + Header().boneOffset); }
    SgmClip& Clip() { return *reinterpret_cast<SgmClip*>(bytes.data() + Header().clipOffset); }
};

TestFile MakeValidFile()
{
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
    header.boneCount = 1;
    header.clipCount = 1;
    header.vertexOffset = Align16(sizeof(SgmHeader));
    header.indexOffset = Align16(header.vertexOffset + 3 * sizeof(SgmVertex));
    header.submeshOffset = Align16(header.indexOffset + sizeof(indices));
    header.boneOffset = Align16(header.submeshOffset + sizeof(SgmSubmesh));
    header.clipOffset = Align16(header.boneOffset + sizeof(SgmBone));
    header.fileSize = Align16(header.clipOffset + sizeof(SgmClip)) + 2 * sizeof(SgmBoneKey);

    SgmVertex vertices[3] = {};
    const float positions[3][3] = {{0, 0, 0}, {0, 1, 0}, {1, 1, 0}};
    for (int i = 0; i < 3; ++i)
    {
        std::memcpy(vertices[i].position, positions[i], sizeof(positions[i]));
        vertices[i].normal[2] = -1.0f;
        vertices[i].weights[0] = kSgmWeightSum; // fully bound to bone 0
    }

    SgmSubmesh submesh{};
    submesh.indexStart = 0;
    submesh.indexCount = 3;
    submesh.baseColor[0] = submesh.baseColor[1] = submesh.baseColor[2] = submesh.baseColor[3] = 1.0f;
    std::memcpy(submesh.name, "Armor", 5);

    SgmBone bone{};
    std::memcpy(bone.name, "Root", 4);
    bone.parentIndex = -1;
    for (int i = 0; i < 16; i += 5)
    {
        bone.inverseBind[i] = 1.0f; // identity
    }

    SgmClip clip{};
    std::memcpy(clip.name, "Idle", 4);
    clip.frameCount = 2;
    clip.boneCount = 1;
    clip.sampleRate = kSgmClipSampleRate;
    clip.flags = kSgmClipFlagLoop;
    clip.keyOffset = Align16(header.clipOffset + sizeof(SgmClip));

    SgmBoneKey keys[2] = {};
    keys[0].rotation[3] = 1.0f;
    keys[1].rotation[3] = 1.0f;

    TestFile file;
    file.bytes.resize(static_cast<std::size_t>(header.fileSize));
    std::memcpy(file.bytes.data(), &header, sizeof(header));
    std::memcpy(file.bytes.data() + header.vertexOffset, vertices, sizeof(vertices));
    std::memcpy(file.bytes.data() + header.indexOffset, indices, sizeof(indices));
    std::memcpy(file.bytes.data() + header.submeshOffset, &submesh, sizeof(submesh));
    std::memcpy(file.bytes.data() + header.boneOffset, &bone, sizeof(bone));
    std::memcpy(file.bytes.data() + header.clipOffset, &clip, sizeof(clip));
    std::memcpy(file.bytes.data() + clip.keyOffset, keys, sizeof(keys));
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
    CHECK(view.bones.size() == 1);
    CHECK(view.clips.size() == 1);
    CHECK(!view.Index32());
    CHECK(view.IndexAt(2) == 2);
    CHECK(test::Near(view.vertices[2].position[0], 1.0f));
    CHECK(view.vertices[2].weights[0] == kSgmWeightSum);
    CHECK(std::strncmp(view.submeshes[0].name, "Armor", kSgmMaxNameLength) == 0);
    CHECK(std::strncmp(view.clips[0].name, "Idle", kSgmMaxBoneNameLength) == 0);
    CHECK(view.ClipKeys(0).size() == 2);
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
    file.Header().vertexStride = 24; // a v1 vertex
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

void TestSubmeshEmissive()
{
    TestFile file = MakeValidFile();
    file.Submesh().emissive = 1.0f;
    SgmView view;
    CHECK(ParseSgm(file.bytes, view) == SgmError::None);
    CHECK(test::Near(view.SubmeshEmissive(0), 1.0f));

    file.Submesh().emissive = 1.5f;
    CHECK(Parse(file) == SgmError::BadSubmeshMaterial);
    file.Submesh().emissive = std::numeric_limits<float>::quiet_NaN();
    CHECK(Parse(file) == SgmError::BadSubmeshMaterial);

    // v2.1 files: these bytes were the tail of a 40-byte name; never validated or read as a factor.
    file = MakeValidFile();
    file.Header().versionMinor = 1;
    std::memcpy(&file.Submesh().emissive, "abcd", 4);
    CHECK(ParseSgm(file.bytes, view) == SgmError::None);
    CHECK(view.SubmeshEmissive(0) == 0.0f);
}

void TestRejectsBadSkeleton()
{
    TestFile file = MakeValidFile();
    file.Header().boneCount = 0;
    CHECK(Parse(file) == SgmError::BadBoneCount);

    file = MakeValidFile();
    file.Header().boneCount = kSgmMaxBones + 1;
    CHECK(Parse(file) == SgmError::BadBoneCount);

    file = MakeValidFile();
    file.Bone().parentIndex = 0; // a bone cannot be its own parent
    CHECK(Parse(file) == SgmError::BadBoneHierarchy);
}

void TestRejectsBadSkinning()
{
    TestFile file = MakeValidFile();
    file.Vertices()[0].joints[2] = 1; // palette has only bone 0
    CHECK(Parse(file) == SgmError::BadJointIndex);

    file = MakeValidFile();
    file.Vertices()[1].weights[0] = kSgmWeightSum - 1; // sums to 254
    CHECK(Parse(file) == SgmError::BadWeightSum);
}

void TestRejectsBadClips()
{
    TestFile file = MakeValidFile();
    file.Clip().frameCount = 0;
    CHECK(Parse(file) == SgmError::BadClip);

    file = MakeValidFile();
    file.Clip().boneCount = 2; // does not match the skeleton
    CHECK(Parse(file) == SgmError::BadClip);

    file = MakeValidFile();
    file.Clip().sampleRate = 24;
    CHECK(Parse(file) == SgmError::BadClip);

    file = MakeValidFile();
    file.Clip().frameCount = 1'000'000; // keys would run past the end of the file
    CHECK(Parse(file) == SgmError::SectionOutOfRange);

    file = MakeValidFile();
    file.Clip().keyOffset += 4;
    CHECK(Parse(file) == SgmError::SectionMisaligned);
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
        {"SubmeshEmissive", TestSubmeshEmissive},
        {"RejectsBadSkeleton", TestRejectsBadSkeleton},
        {"RejectsBadSkinning", TestRejectsBadSkinning},
        {"RejectsBadClips", TestRejectsBadClips},
        {"MissingFile", TestMissingFile},
    };
    return test::RunAll(tests);
}
