// Small C surface over Draco's C++ decoder, so WinPreview can load it with
// LoadLibrary the way it loads the HEIF/JPEG XL decoders (no import library,
// no ABI coupling to a C++ standard library).
//
// glTF's KHR_draco_mesh_compression stores each primitive's attribute ids as
// Draco "unique ids"; the caller passes them through.

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include <draco/compression/decode.h>
#include <draco/core/decoder_buffer.h>
#include <draco/mesh/mesh.h>
#include <draco/point_cloud/point_cloud.h>
#include <draco/attributes/point_attribute.h>

#if defined(_WIN32)
#define WP_EXPORT extern "C" __declspec(dllexport)
#else
#define WP_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace {

bool CopyAttribute(const draco::PointAttribute* attr, int components,
                   std::vector<float>& out, size_t pointCount,
                   const draco::Mesh* mesh) {
    if (!attr || attr->num_components() < components) return false;
    out.assign(pointCount * (size_t)components, 0.0f);
    for (size_t p = 0; p < pointCount; ++p) {
        const draco::AttributeValueIndex valueIndex =
            attr->mapped_index(draco::PointIndex((uint32_t)p));
        if (!attr->ConvertValue<float>(valueIndex, components, &out[p * components])) {
            return false;
        }
    }
    (void)mesh;
    return true;
}

} // namespace

// Returns 0 on success. On failure, *error receives a static string.
WP_EXPORT int wp_draco_decode(const uint8_t* data, size_t size,
                              int32_t positionAttrId, int32_t normalAttrId,
                              float** positions, float** normals,
                              uint32_t** indices, int32_t* indexCount,
                              int32_t* vertexCount, const char** error) {
    if (positions) *positions = nullptr;
    if (normals) *normals = nullptr;
    if (indices) *indices = nullptr;
    if (indexCount) *indexCount = 0;
    if (vertexCount) *vertexCount = 0;
    if (error) *error = "";

    if (!data || size == 0) {
        if (error) *error = "empty Draco buffer";
        return 1;
    }

    draco::DecoderBuffer buffer;
    buffer.Init(reinterpret_cast<const char*>(data), size);

    draco::Decoder decoder;
    auto geometryType = draco::Decoder::GetEncodedGeometryType(&buffer);
    if (!geometryType.ok()) {
        if (error) *error = "not a Draco stream";
        return 2;
    }
    if (geometryType.value() != draco::TRIANGULAR_MESH) {
        if (error) *error = "Draco stream is not a triangular mesh";
        return 3;
    }

    auto statusOrMesh = decoder.DecodeMeshFromBuffer(&buffer);
    if (!statusOrMesh.ok()) {
        if (error) *error = statusOrMesh.status().error_msg();
        return 4;
    }
    std::unique_ptr<draco::Mesh> mesh = std::move(statusOrMesh).value();
    if (!mesh) {
        if (error) *error = "empty mesh";
        return 5;
    }

    const size_t points = mesh->num_points();
    if (points == 0 || points > 8'000'000) {
        if (error) *error = "unreasonable vertex count";
        return 6;
    }

    const draco::PointAttribute* pos = mesh->GetAttributeByUniqueId((uint32_t)positionAttrId);
    if (!pos) {
        if (error) *error = "POSITION attribute missing";
        return 7;
    }
    std::vector<float> posData;
    if (!CopyAttribute(pos, 3, posData, points, mesh.get())) {
        if (error) *error = "POSITION decode failed";
        return 8;
    }

    std::vector<float> nrmData;
    const draco::PointAttribute* nrm =
        (normalAttrId >= 0) ? mesh->GetAttributeByUniqueId((uint32_t)normalAttrId) : nullptr;
    if (nrm) CopyAttribute(nrm, 3, nrmData, points, mesh.get());

    const size_t faces = mesh->num_faces();
    if (faces == 0 || faces > 12'000'000) {
        if (error) *error = "unreasonable face count";
        return 9;
    }
    std::vector<uint32_t> idx(faces * 3);
    for (size_t f = 0; f < faces; ++f) {
        const draco::Mesh::Face& face = mesh->face(draco::FaceIndex((uint32_t)f));
        idx[f * 3 + 0] = face[0].value();
        idx[f * 3 + 1] = face[1].value();
        idx[f * 3 + 2] = face[2].value();
    }

    float* posOut = (float*)std::malloc(posData.size() * sizeof(float));
    if (!posOut) {
        if (error) *error = "out of memory";
        return 10;
    }
    std::memcpy(posOut, posData.data(), posData.size() * sizeof(float));

    float* nrmOut = nullptr;
    if (!nrmData.empty()) {
        nrmOut = (float*)std::malloc(nrmData.size() * sizeof(float));
        if (nrmOut) std::memcpy(nrmOut, nrmData.data(), nrmData.size() * sizeof(float));
    }

    uint32_t* idxOut = (uint32_t*)std::malloc(idx.size() * sizeof(uint32_t));
    if (!idxOut) {
        std::free(posOut);
        std::free(nrmOut);
        if (error) *error = "out of memory";
        return 10;
    }
    std::memcpy(idxOut, idx.data(), idx.size() * sizeof(uint32_t));

    if (positions) *positions = posOut;
    if (normals) *normals = nrmOut;
    if (indices) *indices = idxOut;
    if (indexCount) *indexCount = (int32_t)idx.size();
    if (vertexCount) *vertexCount = (int32_t)points;
    return 0;
}

WP_EXPORT void wp_draco_free(void* p) { std::free(p); }

WP_EXPORT const char* wp_draco_version() { return "1.5.7"; }
