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
# Release builds set this so a missing ONNX Runtime fails instead of quietly
# shipping ggmorse alone.
option(SHDIGI_REQUIRE_CW_NEURAL "Fail the configure step when ONNX Runtime is missing" OFF)
set(SHDIGI_HAVE_ONNX OFF)
if(SHDIGI_CW_NEURAL AND NOT IOS)
  # ONNXRUNTIME_ROOT points at an unpacked Microsoft release (include/, lib/),
  # which is how the Windows build gets it; Homebrew and others ship a config.
  set(ONNXRUNTIME_ROOT "$ENV{ONNXRUNTIME_ROOT}" CACHE PATH "Unpacked ONNX Runtime release")
  find_package(onnxruntime CONFIG QUIET HINTS "${ONNXRUNTIME_ROOT}")
  if(onnxruntime_FOUND)
    set(SHDIGI_HAVE_ONNX ON)
  elseif(ONNXRUNTIME_ROOT)
    find_path(SHDIGI_ONNX_INCLUDE onnxruntime_cxx_api.h
      PATHS "${ONNXRUNTIME_ROOT}/include" "${ONNXRUNTIME_ROOT}/include/onnxruntime" NO_DEFAULT_PATH)
    find_library(SHDIGI_ONNX_LIBRARY onnxruntime PATHS "${ONNXRUNTIME_ROOT}/lib" NO_DEFAULT_PATH)
    if(SHDIGI_ONNX_INCLUDE AND SHDIGI_ONNX_LIBRARY)
      if(WIN32)
        find_file(SHDIGI_ONNX_DLL onnxruntime.dll PATHS "${ONNXRUNTIME_ROOT}/lib" "${ONNXRUNTIME_ROOT}/bin"
          NO_DEFAULT_PATH REQUIRED)
        add_library(onnxruntime::onnxruntime SHARED IMPORTED GLOBAL)
        set_target_properties(onnxruntime::onnxruntime PROPERTIES
          IMPORTED_IMPLIB "${SHDIGI_ONNX_LIBRARY}" IMPORTED_LOCATION "${SHDIGI_ONNX_DLL}")
      else()
        add_library(onnxruntime::onnxruntime UNKNOWN IMPORTED GLOBAL)
        set_target_properties(onnxruntime::onnxruntime PROPERTIES IMPORTED_LOCATION "${SHDIGI_ONNX_LIBRARY}")
      endif()
      set_target_properties(onnxruntime::onnxruntime PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${SHDIGI_ONNX_INCLUDE}")
      set(onnxruntime_VERSION "from ${ONNXRUNTIME_ROOT}")
      set(SHDIGI_HAVE_ONNX ON)
    endif()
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
elseif(SHDIGI_REQUIRE_CW_NEURAL)
  message(FATAL_ERROR "SHDIGI_REQUIRE_CW_NEURAL is set but ONNX Runtime was not found "
                      "(set ONNXRUNTIME_ROOT to an unpacked ONNX Runtime release)")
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
