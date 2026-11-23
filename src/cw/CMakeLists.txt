# SPDX-License-Identifier: GPL-3.0-or-later

set(SHDIGI_THIRD_PARTY "${PROJECT_SOURCE_DIR}/third_party")

# ggmorse (MIT) is vendored with AetherSDR's patches; build it warning-free.
add_library(shdigi_ggmorse STATIC
  ${SHDIGI_THIRD_PARTY}/ggmorse/src/ggmorse.cpp
  ${SHDIGI_THIRD_PARTY}/ggmorse/src/resampler.cpp)
target_include_directories(shdigi_ggmorse
  PUBLIC ${SHDIGI_THIRD_PARTY}/ggmorse/include
  PRIVATE ${SHDIGI_THIRD_PARTY}/ggmorse/src)
if(MSVC)
  target_compile_options(shdigi_ggmorse PRIVATE /w)
else()
  target_compile_options(shdigi_ggmorse PRIVATE -w)
endif()

add_library(shdigi_cw STATIC
  src/CwBackends.cpp
  src/GgmorseBackend.cpp
  src/RationalResampler.cpp)
target_include_directories(shdigi_cw PUBLIC include PRIVATE src)
target_link_libraries(shdigi_cw PRIVATE shdigi_ggmorse)

# The neural decoders need ONNX Runtime. Without it only ggmorse is built.
option(SHDIGI_CW_NEURAL "Build the DeepFist and DeepCW CW decoders when ONNX Runtime is found" ON)
set(SHDIGI_HAVE_ONNX OFF)
if(SHDIGI_CW_NEURAL AND NOT IOS)
  find_package(onnxruntime CONFIG QUIET)
  if(onnxruntime_FOUND)
    set(SHDIGI_HAVE_ONNX ON)
  endif()
endif()
set(SHDIGI_HAVE_ONNX ${SHDIGI_HAVE_ONNX} PARENT_SCOPE)

if(SHDIGI_HAVE_ONNX)
  message(STATUS "CW decoders: ggmorse, DeepFist, DeepCW (ONNX Runtime ${onnxruntime_VERSION})")
  add_library(shdigi_deepfist STATIC
    ${SHDIGI_THIRD_PARTY}/deepfist/DeepFistConditioner.cpp
    ${SHDIGI_THIRD_PARTY}/deepfist/DeepFistSpectrogram.cpp
    ${SHDIGI_THIRD_PARTY}/deepfist/DeepFistCtc.cpp
    ${SHDIGI_THIRD_PARTY}/deepfist/DeepFistModel.cpp)
  target_include_directories(shdigi_deepfist PUBLIC ${SHDIGI_THIRD_PARTY}/deepfist)
  target_link_libraries(shdigi_deepfist PUBLIC onnxruntime::onnxruntime)
  if(MSVC)
    target_compile_options(shdigi_deepfist PRIVATE /w)
  else()
    target_compile_options(shdigi_deepfist PRIVATE -w)
  endif()
  target_sources(shdigi_cw PRIVATE
    src/DeepCwCommitter.cpp
    src/DeepCwEngine.cpp
    src/DeepFistStream.cpp
    src/NeuralBackends.cpp)
  target_compile_definitions(shdigi_cw PUBLIC SHDIGI_HAVE_ONNX PRIVATE HAVE_ONNX)
  target_link_libraries(shdigi_cw PRIVATE shdigi_deepfist onnxruntime::onnxruntime)
else()
  message(STATUS "CW decoders: ggmorse only (ONNX Runtime not found)")
endif()

if(MSVC)
  target_compile_options(shdigi_cw PRIVATE /W4)
else()
  target_compile_options(shdigi_cw PRIVATE -Wall -Wextra)
endif()

if(SHDIGI_HAVE_ONNX AND NOT MSVC)
  # Ported verbatim; the left-context field documents the constructor input.
  set_source_files_properties(src/DeepCwCommitter.cpp PROPERTIES
    COMPILE_OPTIONS "-Wno-unused-private-field")
endif()
