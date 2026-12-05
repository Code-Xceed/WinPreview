#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace WinPreview {

// One vertex in model space. Normals are filled in even when the source format
// does not carry them (STL, OFF, some OBJ exports).
struct ModelVertex {
    float px = 0.0f, py = 0.0f, pz = 0.0f;
    float nx = 0.0f, ny = 0.0f, nz = 0.0f;
    float r = 1.0f, g = 1.0f, b = 1.0f;   // albedo (per-vertex when available)
};

struct ModelInfo {
    std::wstring formatName;      // "OBJ", "STL", "PLY", ...
    std::wstring formatDetail;    // "binary", "ascii", "COFF", ...
    uint64_t triangles = 0;
    uint64_t vertices = 0;
    uint64_t materials = 0;
    float minX = 0.0f, minY = 0.0f, minZ = 0.0f;
    float maxX = 0.0f, maxY = 0.0f, maxZ = 0.0f;
    bool hasVertexColors = false;
    bool hasNormals = false;
    bool isPointCloud = false;
};

// Orbit camera in a right-handed Y-up world. Angles in radians.
struct ModelCamera {
    float yaw = 0.6f;
    float pitch = 0.35f;
    float distance = 3.0f;
    float targetX = 0.0f, targetY = 0.0f, targetZ = 0.0f;
};

struct ModelRenderOptions {
    int width = 0;
    int height = 0;
    int supersample = 2;            // 1 = off, 2 = 2x2 downsampled
    bool smoothShading = true;
    bool wireframe = false;
    bool grid = true;
    bool studioBackground = true;   // gradient + floor; otherwise transparent
    float exposure = 1.0f;
};

class ModelEngine {
public:
    ModelEngine() = default;
    ~ModelEngine();

    ModelEngine(const ModelEngine&) = delete;
    ModelEngine& operator=(const ModelEngine&) = delete;

    // Parses the file; returns false when the format is unsupported or broken.
    bool Open(const std::wstring& path);
    void Close();

    bool IsLoaded() const { return m_loaded; }
    bool IsPointCloud() const { return m_info.isPointCloud; }
    const ModelInfo& Info() const { return m_info; }

    // Places the camera so the whole model fits, looking from a pleasant angle.
    void FitCamera(ModelCamera& cam) const;
    void ClampCamera(ModelCamera& cam) const;
    void Orbit(ModelCamera& cam, float dxPixels, float dyPixels) const;
    void Pan(ModelCamera& cam, float dxPixels, float dyPixels) const;
    void Zoom(ModelCamera& cam, float wheelSteps) const;

    // Software rasterises into a BGRA buffer (top-down, premultiplied alpha)
    // sized opts.width * opts.height.
    bool Render(const ModelCamera& cam, const ModelRenderOptions& opts,
                std::vector<uint32_t>& bgra) const;

    // Rough cost estimate used by the caller to pick a render scale.
    uint64_t TriangleCount() const { return m_info.triangles; }

private:
    struct Impl;
    Impl* m_impl = nullptr;
    ModelInfo m_info;
    bool m_loaded = false;
};

// Format support, kept in one place so the file classifier, the settings page
// and the docs cannot drift apart.
bool IsModelExtension(const std::wstring& lowerExt);
const wchar_t* ModelExtensionList();          // space separated, for docs/UI
bool IsModelExtensionKnownUnsupported(const std::wstring& lowerExt);

} // namespace WinPreview
