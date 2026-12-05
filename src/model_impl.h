#pragma once

// Internal geometry storage shared by the parsers (model_engine.cpp) and the
// rasteriser (model_render.cpp). Not part of the public engine interface.

#include "model_engine.h"

#include <cstdint>
#include <vector>

namespace WinPreview {

struct ModelEngine::Impl {
    std::vector<ModelVertex> verts;
    std::vector<uint32_t> idx;
    std::vector<float> faceN;   // three floats per triangle
};

} // namespace WinPreview
