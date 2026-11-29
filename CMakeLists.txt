cmake_minimum_required(VERSION 3.22)

# Cifrotronika VST3 Digital Twin Plugin - Top-level CMake
project(cifrotronika VERSION 1.0.0 LANGUAGES C CXX)

# Global C++20 standard requirements
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Math definitions
add_compile_definitions(_USE_MATH_DEFINES)

# ------------------------------------------------------------------------------
# JUCE 9.x Integration
# ------------------------------------------------------------------------------
if(NOT DEFINED JUCE_DIR OR JUCE_DIR STREQUAL "")
    if(DEFINED ENV{JUCE_DIR} AND NOT "$ENV{JUCE_DIR}" STREQUAL "")
        set(JUCE_DIR "$ENV{JUCE_DIR}" CACHE PATH "Path to local JUCE installation")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
        set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/JUCE" CACHE PATH "Path to local JUCE installation")
    elseif(EXISTS "$ENV{HOME}/JUCE/CMakeLists.txt")
        set(JUCE_DIR "$ENV{HOME}/JUCE" CACHE PATH "Path to local JUCE installation")
    elseif(EXISTS "C:/JUCE/CMakeLists.txt")
        set(JUCE_DIR "C:/JUCE" CACHE PATH "Path to local JUCE installation")
    else()
        set(JUCE_DIR "" CACHE PATH "Path to local JUCE installation")
    endif()
endif()

if(EXISTS "${JUCE_DIR}/CMakeLists.txt")
    message(STATUS "Configuring JUCE from: ${JUCE_DIR}")
    # EXCLUDE_FROM_ALL ensures JUCE extras and examples are not built by default
    add_subdirectory(${JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE EXCLUDE_FROM_ALL)
else()
    message(FATAL_ERROR "JUCE 9.0.4 not found at '${JUCE_DIR}'. Please supply -DJUCE_DIR=/path/to/JUCE")
endif()

# ------------------------------------------------------------------------------
# Target 1: tapedb_dsp (Pure C++20 DSP Engine Static Library)
# ------------------------------------------------------------------------------
add_library(tapedb_dsp STATIC
    core_dsp/third_party/monocypher/monocypher.c
    core_dsp/third_party/monocypher/monocypher-ed25519.c
    core_dsp/src/LicenseManager.cpp
    core_dsp/src/TapeDbPackage.cpp
    core_dsp/src/PhaseResponseFir.cpp
    core_dsp/src/LinearMasterFir.cpp
    core_dsp/src/HeadBumpFilter.cpp
    core_dsp/src/WallaceLinearFilter.cpp
    core_dsp/src/AzimuthAllpass.cpp
    core_dsp/src/Saturation3dEngine.cpp
    core_dsp/src/HysteresisEngine.cpp
    core_dsp/src/NoiseGenerator.cpp
    core_dsp/src/WowFlutterEngine.cpp
    core_dsp/src/ThdEstimator.cpp
    core_dsp/src/VolterraEngine.cpp
    core_dsp/src/TapeEngine.cpp
)

target_include_directories(tapedb_dsp
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/core_dsp/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/core_dsp/third_party/monocypher
)

target_compile_features(tapedb_dsp PUBLIC cxx_std_20)

target_compile_definitions(tapedb_dsp
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
)

target_compile_options(tapedb_dsp
    PUBLIC
        # Real-time safety flags: -O3 vectorization, no math-errno penalty, keep finite-math off for ADAA isnan/isinf safety
        $<$<CXX_COMPILER_ID:AppleClang,Clang>:-O3 -fno-math-errno -fno-finite-math-only -fno-trapping-math>
    PRIVATE
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-Wall -Wextra -Wpedantic>
)

target_link_libraries(tapedb_dsp
    PUBLIC
        # juce_core provides headless File, JSON, var, MemoryBlock, Result utilities
        juce::juce_core
        juce::juce_audio_basics
        juce::juce_audio_formats
        juce::juce_dsp
)

include(assets/cifrotronika/assets.cmake)
juce_add_binary_data(CifrotronikaAssets
    NAMESPACE CifrotronikaBinary
    HEADER_NAME CifrotronikaBinaryData.h
    SOURCES ${CIFROTRONIKA_BINARY_SOURCES}
)

# ------------------------------------------------------------------------------
# Target 2: cifrotronika (JUCE Audio Plugin VST3 & Standalone, Vendor: DakMega)
# ------------------------------------------------------------------------------
juce_add_plugin(cifrotronika
    PRODUCT_NAME "cifrotronika"
    VERSION "1.0.0"
    BUILD_VERSION "1.0.0"
    BUNDLE_ID "com.dakmega.cifrotronika"
    COMPANY_NAME "DakMega"
    PLUGIN_NAME "cifrotronika"
    PLUGIN_MANUFACTURER_CODE "DkMg"
    PLUGIN_CODE "Cfr1"
    FORMATS VST3 Standalone
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES "Fx" "Dynamics"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
)

# Add aliases for canonical target naming
add_library(tapedb_vst ALIAS cifrotronika)
add_library(TapeDbVst ALIAS cifrotronika)

target_sources(cifrotronika
    PRIVATE
        plugin/src/TapeDbAudioProcessor.cpp
        plugin/src/TapeDbAudioProcessorEditor.cpp
        plugin/src/CifrotronikaAssets.cpp
)

target_include_directories(cifrotronika
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/plugin/include>
        $<INSTALL_INTERFACE:include>
)

target_compile_definitions(cifrotronika
    PUBLIC
        # Prevent JUCE 9.0.4 legacy VST2 UID warning
        JUCE_VST3_CAN_REPLACE_VST2=0
        # Disable heavy unused subsystems
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
)

target_link_libraries(cifrotronika
    PRIVATE
        tapedb_dsp
        CifrotronikaAssets
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# ------------------------------------------------------------------------------
# Target 3: tapedb_tests (Headless C++ Test Runner Executable)
# ------------------------------------------------------------------------------
enable_testing()

add_executable(tapedb_tests
    tests/src/MainTestRunner.cpp
    tests/src/TestPackageParser.cpp
    tests/src/TestPreciseSimulation.cpp
    tests/src/TestLinearDsp.cpp
    tests/src/TestNonlinearDsp.cpp
    tests/src/TestTapeTwinValidator.cpp
)

target_include_directories(tapedb_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/core_dsp/include
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/include
)

target_compile_features(tapedb_tests PRIVATE cxx_std_20)

target_compile_options(tapedb_tests
    PRIVATE
        $<$<CXX_COMPILER_ID:AppleClang,Clang>:-O3 -fno-math-errno -fno-finite-math-only -fno-trapping-math>
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-Wall -Wextra>
)

target_link_libraries(tapedb_tests
    PRIVATE
        tapedb_dsp
        juce::juce_core
)

add_test(NAME TapeDbTests COMMAND tapedb_tests)

# Minimal headless AudioProcessor target test (no editor/window is created).
add_executable(tapedb_plugin_tests
    tests/src/MainTestRunner.cpp
    tests/src/TestPluginProcessor.cpp
    plugin/src/TapeDbAudioProcessor.cpp
    plugin/src/TapeDbAudioProcessorEditor.cpp
    plugin/src/CifrotronikaAssets.cpp
)

target_include_directories(tapedb_plugin_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/core_dsp/include
        ${CMAKE_CURRENT_SOURCE_DIR}/plugin/include
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/include
)

target_compile_features(tapedb_plugin_tests PRIVATE cxx_std_20)
target_compile_definitions(tapedb_plugin_tests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_compile_options(tapedb_plugin_tests
    PRIVATE
        $<$<CXX_COMPILER_ID:AppleClang,Clang>:-O3 -fno-math-errno -fno-finite-math-only -fno-trapping-math>
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-Wall -Wextra>
)

target_link_libraries(tapedb_plugin_tests
    PRIVATE
        tapedb_dsp
        CifrotronikaAssets
        juce::juce_audio_processors
        juce::juce_audio_utils
)

add_test(NAME TapeDbPluginTests COMMAND tapedb_plugin_tests)

add_executable(tapedb_vst3_host_test
    tools/Vst3HostTest.cpp
)

target_compile_features(tapedb_vst3_host_test PRIVATE cxx_std_20)
target_compile_definitions(tapedb_vst3_host_test PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
)
target_compile_options(tapedb_vst3_host_test
    PRIVATE
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-Wall -Wextra>
)
target_link_libraries(tapedb_vst3_host_test
    PRIVATE
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
add_dependencies(tapedb_vst3_host_test cifrotronika_VST3)
add_test(NAME TapeDbVst3HostTest COMMAND tapedb_vst3_host_test
    "${CMAKE_BINARY_DIR}/cifrotronika_artefacts/$<CONFIG>/VST3/cifrotronika.vst3"
    "${CMAKE_BINARY_DIR}/validation"
)

# ------------------------------------------------------------------------------
# Target 4: tapedb_stress_tests (Adversarial Stress Test Runner)
# ------------------------------------------------------------------------------
add_executable(tapedb_stress_tests
    tests/src/TestAdversarialStressRunner.cpp
)

target_include_directories(tapedb_stress_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/core_dsp/include
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/include
)

target_compile_features(tapedb_stress_tests PRIVATE cxx_std_20)

target_compile_options(tapedb_stress_tests
    PRIVATE
        $<$<CXX_COMPILER_ID:AppleClang,Clang>:-O3 -fno-math-errno -fno-finite-math-only -fno-trapping-math>
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-Wall -Wextra>
)

target_link_libraries(tapedb_stress_tests
    PRIVATE
        tapedb_dsp
        juce::juce_core
)

add_test(NAME TapeDbStressTests COMMAND tapedb_stress_tests)

# ------------------------------------------------------------------------------
# Target 5: tapedb_process_wav (Offline WAV Processing CLI)
# ------------------------------------------------------------------------------
add_executable(tapedb_process_wav
    tools/TapeDbProcessWav.cpp
)

target_include_directories(tapedb_process_wav
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/core_dsp/include
)

target_compile_features(tapedb_process_wav PRIVATE cxx_std_20)

target_compile_options(tapedb_process_wav
    PRIVATE
        $<$<CXX_COMPILER_ID:AppleClang,Clang>:-O3 -fno-math-errno -fno-finite-math-only -fno-trapping-math>
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-Wall -Wextra>
)

target_link_libraries(tapedb_process_wav
    PRIVATE
        tapedb_dsp
        juce::juce_core
        juce::juce_audio_basics
        juce::juce_audio_formats
)

