// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/cw/CwDecoderBackend.hpp"

namespace shdigi::cw {

// directory holds model.onnx (DeepCW) or deepfist.onnx + deepfist.onnx.json.
std::unique_ptr<ICwDecoderBackend> createDeepCwBackend(const std::string& directory);
std::unique_ptr<ICwDecoderBackend> createDeepFistBackend(const std::string& directory);

}  // namespace shdigi::cw
