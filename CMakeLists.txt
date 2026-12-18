cmake_minimum_required(VERSION 3.24)
project(SosEngineCore VERSION 1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(APPLE)
    enable_language(OBJCXX)
endif()
if(UNIX AND NOT APPLE)
    set(OpenGL_GL_PREFERENCE GLVND)
endif()

option(SOS_BUILD_TESTS "Build regression suites" ${PROJECT_IS_TOP_LEVEL})
option(SOS_BUILD_EDITOR "Build SOS Studio desktop editor" ${PROJECT_IS_TOP_LEVEL})
option(SOS_BUILD_RUNTIME "Build standalone SosRuntime game executable" ${PROJECT_IS_TOP_LEVEL})
option(SOS_ENABLE_WARNINGS "Enable compiler warnings on SOS targets" ${PROJECT_IS_TOP_LEVEL})
option(SOS_ENABLE_IPO "Enable Link-Time Optimization (IPO/LTO) for Release builds" OFF)
option(SOS_ENABLE_TRACY "Enable Tracy profiler instrumentation" OFF)
option(SOS_ENABLE_ASAN "Enable AddressSanitizer on SOS targets" OFF)
option(SOS_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer on SOS targets" OFF)
option(SOS_ENABLE_TSAN "Enable ThreadSanitizer on SOS targets" OFF)
option(SOS_NATIVE_CPU "Optimize for host CPU (-mcpu=native / -march=native)" OFF)

if(SOS_ENABLE_TSAN AND (SOS_ENABLE_ASAN OR SOS_ENABLE_UBSAN))
    message(FATAL_ERROR "SOS_ENABLE_TSAN cannot be combined with ASAN or UBSAN")
endif()

set(_sos_ipo_supported FALSE)
if(SOS_ENABLE_IPO AND NOT SOS_ENABLE_ASAN AND NOT SOS_ENABLE_UBSAN AND NOT SOS_ENABLE_TSAN)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT _sos_ipo_supported OUTPUT _sos_ipo_err)
    if(NOT _sos_ipo_supported)
        message(STATUS "SOS IPO requested but unavailable: ${_sos_ipo_err}")
    endif()
endif()

function(sos_apply_build_options target)
    if(SOS_ENABLE_WARNINGS)
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra)
        endif()
    endif()
    if(SOS_NATIVE_CPU AND NOT MSVC)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64")
            target_compile_options(${target} PRIVATE -mcpu=native)
        else()
            target_compile_options(${target} PRIVATE -march=native)
        endif()
    endif()
    if(NOT MSVC)
        set(_san_flags "")
        if(SOS_ENABLE_ASAN)
            list(APPEND _san_flags address)
        endif()
        if(SOS_ENABLE_UBSAN)
            list(APPEND _san_flags undefined)
        endif()
        if(SOS_ENABLE_TSAN)
            list(APPEND _san_flags thread)
        endif()
        if(_san_flags)
            string(JOIN "," _san_csv ${_san_flags})
            target_compile_options(${target} PRIVATE -fsanitize=${_san_csv} -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=${_san_csv})
        endif()
    endif()
    if(_sos_ipo_supported)
        set_property(TARGET ${target} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        set_property(TARGET ${target} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
    endif()
endfunction()

find_package(Threads REQUIRED)
find_package(OpenGL REQUIRED)
include(cmake/Dependencies.cmake)
include(cmake/FilamentMaterials.cmake)
set(SOS_ALL_FILAMAT "")
foreach(_mat_file
    materials/sos_ui_sdf.mat
    materials/sos_standard_pbr.mat
    materials/sos_standard_pbr_mask.mat
    materials/sos_standard_pbr_fade.mat
    materials/sos_stylized_toon.mat
    materials/sos_terrain_4layer.mat
    materials/sos_solid_matcap.mat
    materials/sos_debug_line.mat)
    sos_compile_material(_mat_out "${_mat_file}" "${CMAKE_BINARY_DIR}/materials")
    list(APPEND SOS_ALL_FILAMAT "${_mat_out}")
endforeach()
add_custom_target(SosMaterials DEPENDS ${SOS_ALL_FILAMAT})
find_package(SFML 2.6 COMPONENTS window system QUIET)
if(NOT SFML_FOUND)
    include(FetchContent)
    set(SFML_BUILD_GRAPHICS OFF CACHE BOOL "" FORCE)
    set(SFML_BUILD_AUDIO OFF CACHE BOOL "" FORCE)
    set(SFML_BUILD_NETWORK OFF CACHE BOOL "" FORCE)
    set(SFML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SFML_BUILD_DOC OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF)
    FetchContent_Declare(sfml
        URL https://codeload.github.com/SFML/SFML/tar.gz/refs/tags/2.6.2
        URL_HASH SHA256=15ff4d608a018f287c6a885db0a2da86ea389e516d2323629e4d4407a7ce047f
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(sfml)
endif()
add_library(SosCore STATIC
    src/core/Log.cpp
    src/core/EventQueue.cpp src/core/SeedRouter.cpp src/core/WorldState.cpp
    src/pcg/BiomeType.cpp src/pcg/Noise.cpp src/pcg/BiomeGenerator.cpp src/pcg/TerrainGenerator.cpp
    src/pcg/CaveGenerator.cpp src/pcg/StructureGenerator.cpp src/pcg/FloraScatter.cpp
    src/pcg/Compositor.cpp src/pcg/TemporalEngine.cpp src/world/ChunkStreamer.cpp
    src/mesh/MarchingCubes.cpp src/mesh/ChunkMesher.cpp src/physics/RigidBody.cpp
    src/physics/CollisionWorld.cpp src/physics/BodyPartition.cpp src/physics/Solver.cpp src/physics/PhysicsEngine.cpp
    src/player/PlayerState.cpp src/player/FirstPersonController.cpp src/render/Camera.cpp)
target_sources(SosCore PRIVATE
    src/scene/Scene.cpp src/scene/ScenePhysics.cpp src/scene/SceneManager.cpp src/scene/Entity.cpp
    src/scene/TransformComponent.cpp src/scene/ProceduralWorld.cpp src/scene/AnimationPlayer.cpp
    src/scene/SceneAudio.cpp src/scene/ParticleSystem.cpp src/scene/TimeOfDay.cpp
    src/scene/TerrainAsset.cpp src/scene/ScriptBehavior.cpp src/scene/BehaviorRegistry.cpp
    src/scene/SceneSerializer.cpp
    src/ai/NavGrid.cpp src/ai/NavAgent.cpp
    src/assets/TextureLoader.cpp src/assets/FontLoader.cpp src/assets/ModelAsset.cpp src/assets/ObjLoader.cpp src/assets/GltfLoader.cpp
    src/audio/AudioLoader.cpp src/audio/SoundSynth.cpp src/audio/AudioMixer.cpp
    src/mesh/PrimitiveFactory.cpp
    src/render/CameraRig.cpp src/render/DebugDraw.cpp
    src/game/HudCanvas.cpp src/game/UiContext.cpp src/game/UiDockLayout.cpp src/game/UiDocument.cpp
    src/game/DataDrivenScene.cpp src/game/SettingsMenu.cpp src/game/SettingsCodec.cpp src/input/InputMap.cpp
    src/game/CharacterMotor.cpp src/physics/Raycast.cpp src/physics/Sweep.cpp)
target_compile_features(SosCore PUBLIC cxx_std_20)
target_include_directories(SosCore PUBLIC include)
target_include_directories(SosCore SYSTEM PRIVATE third_party)
target_link_libraries(SosCore PUBLIC Threads::Threads EnTT::EnTT glm::glm nlohmann_json::nlohmann_json spdlog::spdlog)
if(SOS_ENABLE_TRACY)
    target_link_libraries(SosCore PUBLIC Tracy::TracyClient)
endif()
sos_apply_build_options(SosCore)

add_library(SosEngineLib STATIC
    src/game/GameHost.cpp
    src/platform/SdlWindow.cpp
    src/platform/SdlInput.cpp
    src/render/FilamentRenderer.cpp
    src/render/FilamentHudRenderer.cpp
    src/render/IblManager.cpp
    src/render/GltfManager.cpp
    src/render/TerrainRenderer.cpp
    src/render/DebugRenderer.cpp)
add_dependencies(SosEngineLib SosMaterials)
target_link_libraries(SosEngineLib PUBLIC
    SosCore
    SDL3::SDL3-static
    Filament::Filament
    Filament::GltfIO
    Filament::IblPrefilter)
sos_apply_build_options(SosEngineLib)

if(WIN32)
    target_compile_definitions(SosEngineLib PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_sources(SosEngineLib PRIVATE src/audio/AudioDeviceWin.cpp)
    target_link_libraries(SosEngineLib PUBLIC ole32)
endif()
if(APPLE)
    set_target_properties(SosEngineLib PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
    target_sources(SosEngineLib PRIVATE src/audio/AudioDeviceMac.mm)
    target_link_libraries(SosEngineLib PUBLIC "-framework AppKit" "-framework AudioToolbox")
else()
    if(NOT WIN32)
        target_sources(SosEngineLib PRIVATE src/audio/AudioDeviceLinux.cpp)
        target_link_libraries(SosEngineLib PUBLIC ${CMAKE_DL_LIBS})
    endif()
endif()

if(SOS_BUILD_EDITOR)
    add_library(SosEditorLib STATIC
        editor/src/EditorState.cpp
        editor/src/UndoStack.cpp
        editor/src/EditorCamera.cpp
        editor/src/ViewportPicker.cpp
        editor/src/GizmoController.cpp
        editor/src/PieController.cpp
        editor/src/ProjectWorkspace.cpp
        editor/src/AssetDatabase.cpp
        editor/src/AssetActions.cpp
        editor/src/TerrainBrushTool.cpp
        editor/src/DebugVisualizer.cpp
        editor/src/ProjectExporter.cpp
        editor/src/EditorPanels.cpp)
    target_include_directories(SosEditorLib PUBLIC editor/include)
    target_link_libraries(SosEditorLib PUBLIC SosCore)
    sos_apply_build_options(SosEditorLib)

    add_executable(SosEditor
        editor/src/main.cpp
        editor/src/EditorApp.cpp)
    if(WIN32)
        target_sources(SosEditor PRIVATE editor/src/FileDialogWin.cpp)
        target_link_libraries(SosEditor PRIVATE comdlg32)
    elseif(APPLE)
        set_source_files_properties(editor/src/FileDialogMac.mm PROPERTIES
            COMPILE_OPTIONS "-fobjc-arc")
        target_sources(SosEditor PRIVATE editor/src/FileDialogMac.mm)
    else()
        target_sources(SosEditor PRIVATE editor/src/FileDialogFallback.cpp)
    endif()
    target_link_libraries(SosEditor PRIVATE SosEditorLib SosEngineLib)
    sos_apply_build_options(SosEditor)
    # Phase 4 reconnects EditorApp.cpp to SDL3 + Filament; exclude from default ALL during Phase 2-3.
    set_target_properties(SosEditor PROPERTIES EXCLUDE_FROM_ALL TRUE)
endif()

if(SOS_BUILD_RUNTIME)
    add_executable(SosRuntime runtime/main.cpp)
    target_link_libraries(SosRuntime PRIVATE SosEngineLib)
    sos_apply_build_options(SosRuntime)
    sos_deploy_runtime_assets(SosRuntime "${SOS_ALL_FILAMAT}")
endif()

if(SOS_BUILD_TESTS)
    enable_testing()
    add_executable(SosTests tests/DeterminismTests.cpp)
    target_link_libraries(SosTests PRIVATE SosCore)
    sos_apply_build_options(SosTests)
    add_test(NAME SosDeterminism COMMAND SosTests)

    add_executable(SosSimulationTests tests/SimulationTests.cpp)
    target_link_libraries(SosSimulationTests PRIVATE SosCore sfml-window)
    sos_apply_build_options(SosSimulationTests)
    add_test(NAME SosSimulation COMMAND SosSimulationTests)

    add_executable(SosSceneTests tests/SceneTests.cpp)
    target_link_libraries(SosSceneTests PRIVATE SosCore)
    sos_apply_build_options(SosSceneTests)
    add_test(NAME SosScenes COMMAND SosSceneTests)

    add_executable(SosAudioTests tests/AudioTests.cpp)
    target_link_libraries(SosAudioTests PRIVATE SosCore)
    sos_apply_build_options(SosAudioTests)
    add_test(NAME SosAudio COMMAND SosAudioTests)

    add_executable(SosEngineLinkTests tests/EngineLinkTest.cpp)
    target_link_libraries(SosEngineLinkTests PRIVATE SosEngineLib)
    sos_apply_build_options(SosEngineLinkTests)
    sos_deploy_runtime_assets(SosEngineLinkTests "${SOS_ALL_FILAMAT}")
    add_test(NAME SosEngineLink COMMAND SosEngineLinkTests)

    if(SOS_BUILD_EDITOR)
        add_executable(SosEditorTests tests/EditorTests.cpp)
        target_link_libraries(SosEditorTests PRIVATE SosEditorLib)
        sos_apply_build_options(SosEditorTests)
        add_test(NAME SosEditor COMMAND SosEditorTests)
    endif()

    add_executable(SosGpuTests EXCLUDE_FROM_ALL tests/GpuLifetimeTests.cpp)
    target_link_libraries(SosGpuTests PRIVATE SosEngineLib)
    sos_apply_build_options(SosGpuTests)
    sos_deploy_runtime_assets(SosGpuTests "${SOS_ALL_FILAMAT}")

    add_executable(SosBootstrap
        tests/V2BootstrapSmoke.cpp)
    target_link_libraries(SosBootstrap PRIVATE SosEngineLib Jolt)
    target_compile_definitions(SosBootstrap PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    sos_apply_build_options(SosBootstrap)
    sos_deploy_runtime_assets(SosBootstrap "${SOS_ALL_FILAMAT}")
    if(APPLE)
        target_compile_definitions(SosGpuTests PRIVATE GL_SILENCE_DEPRECATION)
        add_executable(SosMouseTests EXCLUDE_FROM_ALL tests/RelativeMouseMacTests.mm)
        add_executable(SosWindowKeysTests EXCLUDE_FROM_ALL tests/WindowKeysMacTests.mm)
        foreach(target SosMouseTests SosWindowKeysTests)
            set_target_properties(${target} PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
            target_link_libraries(${target} PRIVATE SosEngineLib "-framework CoreGraphics")
            sos_apply_build_options(${target})
        endforeach()
    endif()
endif()
