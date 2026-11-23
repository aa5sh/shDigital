// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/cw/CwDecoderBackend.hpp"

#include "GgmorseBackend.hpp"
#ifdef SHDIGI_HAVE_ONNX
#include "NeuralBackends.hpp"
#endif

namespace shdigi::cw {

std::vector<CwBackendInfo> availableBackends() {
  std::vector<CwBackendInfo> backends{{"ggmorse", "ggmorse", false}};
#ifdef SHDIGI_HAVE_ONNX
  backends.push_back({"deepfist", "DeepFist (neural)", true});
  backends.push_back({"deepcw", "DeepCW (neural)", true});
#endif
  return backends;
}

std::unique_ptr<ICwDecoderBackend> createBackend(const std::string_view key,
                                                 [[maybe_unused]] const std::string& modelDirectory) {
  if (key == "ggmorse") return std::make_unique<GgmorseBackend>();
#ifdef SHDIGI_HAVE_ONNX
  if (key == "deepfist") return createDeepFistBackend(modelDirectory);
  if (key == "deepcw") return createDeepCwBackend(modelDirectory);
#endif
  return nullptr;
}

}  // namespace shdigi::cw
