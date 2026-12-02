// soulgem-inspect: validates a cooked .sgm and prints what is inside.
//
//   soulgem-inspect <file.sgm> [--strict]
//
// Beyond the reader's structural checks it verifies winding: for every triangle, the geometric
// normal (clockwise front, left-handed) must agree with the authored vertex normals. A cook with the
// wrong axis conversion shows up here as ~100% inverted triangles instead of as an inside-out model
// on screen. --strict turns inverted triangles into a non-zero exit code (used by CTest).

#include "Soulgem/SgmReader.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{

struct Float3
{
    float x, y, z;
};

Float3 Load(const float v[3]) { return {v[0], v[1], v[2]}; }
Float3 Sub(Float3 a, Float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Float3 Add(Float3 a, Float3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
float Dot(Float3 a, Float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Float3 Cross(Float3 a, Float3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct WindingReport
{
    std::uint32_t inverted = 0;
    std::uint32_t degenerate = 0;
};

WindingReport CheckWinding(const soulgem::SgmView& view)
{
    WindingReport report;
    for (std::size_t t = 0; t + 2 < view.indexBytes.size() / view.IndexStride(); t += 3)
    {
        const soulgem::SgmVertex& a = view.vertices[view.IndexAt(t)];
        const soulgem::SgmVertex& b = view.vertices[view.IndexAt(t + 1)];
        const soulgem::SgmVertex& c = view.vertices[view.IndexAt(t + 2)];
        // Engine convention: cross(b - a, c - a) points out of a clockwise front face (see Renderer/Mesh.cpp).
        const Float3 face = Cross(Sub(Load(b.position), Load(a.position)), Sub(Load(c.position), Load(a.position)));
        if (Dot(face, face) < 1e-14f)
        {
            ++report.degenerate;
            continue;
        }
        const Float3 authored = Add(Add(Load(a.normal), Load(b.normal)), Load(c.normal));
        if (Dot(face, authored) < 0.0f)
        {
            ++report.inverted;
        }
    }
    return report;
}

void PrintName(const char (&name)[soulgem::kSgmMaxNameLength])
{
    const std::size_t length = strnlen(name, soulgem::kSgmMaxNameLength);
    std::printf("%.*s", static_cast<int>(length), name);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: soulgem-inspect <file.sgm> [--strict]\n");
        return 2;
    }
    const bool strict = argc > 2 && std::strcmp(argv[2], "--strict") == 0;

    soulgem::SgmFile file;
    const soulgem::SgmError error = soulgem::LoadSgmFile(argv[1], file);
    if (error != soulgem::SgmError::None)
    {
        const std::string_view message = soulgem::ToString(error);
        std::fprintf(stderr, "%s: INVALID (%.*s)\n", argv[1], static_cast<int>(message.size()), message.data());
        return 1;
    }

    const soulgem::SgmView& view = file.view;
    const soulgem::SgmHeader& h = *view.header;
    std::printf("%s: Soulgem Mesh v%u.%u, %llu bytes, source crc32 %08X\n", argv[1], h.versionMajor, h.versionMinor,
                static_cast<unsigned long long>(h.fileSize), h.sourceHash);
    std::printf("  vertices  %u (stride %u)\n", h.vertexCount, h.vertexStride);
    std::printf("  triangles %u (%s indices)\n", h.indexCount / 3, view.Index32() ? "u32" : "u16");
    std::printf("  bounds    min (%.3f, %.3f, %.3f)  max (%.3f, %.3f, %.3f)\n", h.boundsMin[0], h.boundsMin[1],
                h.boundsMin[2], h.boundsMax[0], h.boundsMax[1], h.boundsMax[2]);
    std::printf("  submeshes %u\n", h.submeshCount);
    for (std::size_t i = 0; i < view.submeshes.size(); ++i)
    {
        const soulgem::SgmSubmesh& s = view.submeshes[i];
        std::printf("    [");
        PrintName(s.name);
        std::printf("] indices %u..%u  color (%.2f, %.2f, %.2f, %.2f)  emissive %.2f\n", s.indexStart,
                    s.indexStart + s.indexCount, s.baseColor[0], s.baseColor[1], s.baseColor[2], s.baseColor[3],
                    view.SubmeshEmissive(i));
    }

    const WindingReport winding = CheckWinding(view);
    std::printf("  winding   %u inverted, %u degenerate of %u triangles\n", winding.inverted, winding.degenerate,
                h.indexCount / 3);
    return strict && winding.inverted > 0 ? 1 : 0;
}
