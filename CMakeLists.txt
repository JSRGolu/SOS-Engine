cmake_minimum_required(VERSION 3.24)
project(StartaEngineCore VERSION 1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(APPLE)
    enable_language(OBJCXX)
endif()
if(UNIX AND NOT APPLE)
    set(OpenGL_GL_PREFERENCE GLVND)
endif()

option(STARTA_BUILD_TESTS "Build regression suites" ${PROJECT_IS_TOP_LEVEL})
option(STARTA_ENABLE_WARNINGS "Enable compiler warnings on Starta targets" ${PROJECT_IS_TOP_LEVEL})
option(STARTA_ENABLE_IPO "Enable Link-Time Optimization (IPO/LTO) for Release builds" OFF)
option(STARTA_ENABLE_ASAN "Enable AddressSanitizer on Starta targets" OFF)
option(STARTA_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer on Starta targets" OFF)
option(STARTA_ENABLE_TSAN "Enable ThreadSanitizer on Starta targets" OFF)
option(STARTA_NATIVE_CPU "Optimize for host CPU (-mcpu=native / -march=native)" OFF)

if(STARTA_ENABLE_TSAN AND (STARTA_ENABLE_ASAN OR STARTA_ENABLE_UBSAN))
    message(FATAL_ERROR "STARTA_ENABLE_TSAN cannot be combined with ASAN or UBSAN")
endif()

set(_starta_ipo_supported FALSE)
if(STARTA_ENABLE_IPO AND NOT STARTA_ENABLE_ASAN AND NOT STARTA_ENABLE_UBSAN AND NOT STARTA_ENABLE_TSAN)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT _starta_ipo_supported OUTPUT _starta_ipo_err)
    if(NOT _starta_ipo_supported)
        message(STATUS "Starta IPO requested but unavailable: ${_starta_ipo_err}")
    endif()
endif()

function(starta_apply_build_options target)
    if(STARTA_ENABLE_WARNINGS)
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra)
        endif()
    endif()
    if(STARTA_NATIVE_CPU AND NOT MSVC)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64")
            target_compile_options(${target} PRIVATE -mcpu=native)
        else()
            target_compile_options(${target} PRIVATE -march=native)
        endif()
    endif()
    if(NOT MSVC)
        set(_san_flags "")
        if(STARTA_ENABLE_ASAN)
            list(APPEND _san_flags address)
        endif()
        if(STARTA_ENABLE_UBSAN)
            list(APPEND _san_flags undefined)
        endif()
        if(STARTA_ENABLE_TSAN)
            list(APPEND _san_flags thread)
        endif()
        if(_san_flags)
            string(JOIN "," _san_csv ${_san_flags})
            target_compile_options(${target} PRIVATE -fsanitize=${_san_csv} -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=${_san_csv})
        endif()
    endif()
    if(_starta_ipo_supported)
        set_property(TARGET ${target} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        set_property(TARGET ${target} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
    endif()
endfunction()

find_package(Threads REQUIRED)
find_package(OpenGL REQUIRED)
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
add_library(StartaCore STATIC
    src/core/EventQueue.cpp src/core/SeedRouter.cpp src/core/WorldState.cpp
    src/pcg/BiomeType.cpp src/pcg/Noise.cpp src/pcg/BiomeGenerator.cpp src/pcg/TerrainGenerator.cpp
    src/pcg/CaveGenerator.cpp src/pcg/StructureGenerator.cpp src/pcg/FloraScatter.cpp
    src/pcg/Compositor.cpp src/pcg/TemporalEngine.cpp src/world/ChunkStreamer.cpp
    src/mesh/MarchingCubes.cpp src/mesh/ChunkMesher.cpp src/physics/RigidBody.cpp
    src/physics/CollisionWorld.cpp src/physics/BodyPartition.cpp src/physics/Solver.cpp src/physics/PhysicsEngine.cpp
    src/player/PlayerState.cpp src/player/FirstPersonController.cpp src/render/Camera.cpp)
target_sources(StartaCore PRIVATE
    src/scene/Scene.cpp src/scene/ScenePhysics.cpp src/scene/SceneManager.cpp src/scene/Entity.cpp
    src/scene/TransformComponent.cpp src/scene/ProceduralWorld.cpp src/scene/AnimationPlayer.cpp
    src/scene/SceneAudio.cpp src/scene/ParticleSystem.cpp src/scene/TimeOfDay.cpp
    src/scene/SceneSerializer.cpp
    src/ai/NavGrid.cpp src/ai/NavAgent.cpp
    src/assets/TextureLoader.cpp src/assets/FontLoader.cpp src/assets/ModelAsset.cpp src/assets/ObjLoader.cpp src/assets/GltfLoader.cpp
    src/audio/AudioLoader.cpp src/audio/SoundSynth.cpp src/audio/AudioMixer.cpp
    src/mesh/PrimitiveFactory.cpp
    src/render/CameraRig.cpp src/game/HudCanvas.cpp src/game/UiContext.cpp src/game/UiDocument.cpp
    src/game/SettingsMenu.cpp src/game/SettingsCodec.cpp src/input/InputMap.cpp
    src/game/CharacterMotor.cpp src/physics/Raycast.cpp src/physics/Sweep.cpp)
target_compile_features(StartaCore PUBLIC cxx_std_20)
target_include_directories(StartaCore PUBLIC include)
target_include_directories(StartaCore SYSTEM PRIVATE third_party)
target_link_libraries(StartaCore PUBLIC Threads::Threads)
starta_apply_build_options(StartaCore)

add_library(StartaEngineLib STATIC src/game/GameHost.cpp src/input/GameWindowInput.cpp src/input/InputHandler.cpp
    src/render/GpuMesh.cpp src/render/ShadowMap.cpp src/render/SkyProbe.cpp src/render/TextureCache.cpp
    src/render/RenderTarget.cpp src/render/PresentPass.cpp src/render/FrameStats.cpp
    src/render/ShaderProgram.cpp src/render/Renderer.cpp src/render/HudOverlay.cpp src/render/SeedEditor.cpp)
target_link_libraries(StartaEngineLib PUBLIC StartaCore sfml-window sfml-system OpenGL::GL)
starta_apply_build_options(StartaEngineLib)

if(WIN32)
    target_compile_definitions(StartaEngineLib PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_sources(StartaEngineLib PRIVATE src/audio/AudioDeviceWin.cpp)
    target_link_libraries(StartaEngineLib PUBLIC ole32)
endif()
if(APPLE)
    set_target_properties(StartaEngineLib PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
    target_sources(StartaEngineLib PRIVATE src/input/RelativeMouseMac.mm src/game/WindowSurfaceMac.mm
        src/audio/AudioDeviceMac.mm)
    target_link_libraries(StartaEngineLib PUBLIC "-framework AppKit" "-framework AudioToolbox")
    target_compile_definitions(StartaEngineLib PRIVATE GL_SILENCE_DEPRECATION)
else()
    target_sources(StartaEngineLib PRIVATE src/input/RelativeMouse.cpp src/game/WindowSurface.cpp)
    if(NOT WIN32)
        target_sources(StartaEngineLib PRIVATE src/audio/AudioDeviceLinux.cpp)
        target_link_libraries(StartaEngineLib PUBLIC ${CMAKE_DL_LIBS})
    endif()
endif()

if(STARTA_BUILD_TESTS)
    enable_testing()
    add_executable(StartaTests tests/DeterminismTests.cpp)
    target_link_libraries(StartaTests PRIVATE StartaCore)
    starta_apply_build_options(StartaTests)
    add_test(NAME StartaDeterminism COMMAND StartaTests)

    add_executable(StartaSimulationTests tests/SimulationTests.cpp)
    target_link_libraries(StartaSimulationTests PRIVATE StartaCore sfml-window)
    starta_apply_build_options(StartaSimulationTests)
    add_test(NAME StartaSimulation COMMAND StartaSimulationTests)

    add_executable(StartaSceneTests tests/SceneTests.cpp)
    target_link_libraries(StartaSceneTests PRIVATE StartaCore)
    starta_apply_build_options(StartaSceneTests)
    add_test(NAME StartaScenes COMMAND StartaSceneTests)

    add_executable(StartaAudioTests tests/AudioTests.cpp)
    target_link_libraries(StartaAudioTests PRIVATE StartaCore)
    starta_apply_build_options(StartaAudioTests)
    add_test(NAME StartaAudio COMMAND StartaAudioTests)

    add_executable(StartaEngineLinkTests tests/EngineLinkTest.cpp)
    target_link_libraries(StartaEngineLinkTests PRIVATE StartaEngineLib)
    starta_apply_build_options(StartaEngineLinkTests)
    add_test(NAME StartaEngineLink COMMAND StartaEngineLinkTests)

    add_executable(StartaGpuTests EXCLUDE_FROM_ALL tests/GpuLifetimeTests.cpp)
    target_link_libraries(StartaGpuTests PRIVATE StartaEngineLib)
    starta_apply_build_options(StartaGpuTests)
    if(APPLE)
        target_compile_definitions(StartaGpuTests PRIVATE GL_SILENCE_DEPRECATION)
        add_executable(StartaMouseTests EXCLUDE_FROM_ALL tests/RelativeMouseMacTests.mm)
        add_executable(StartaWindowKeysTests EXCLUDE_FROM_ALL tests/WindowKeysMacTests.mm)
        foreach(target StartaMouseTests StartaWindowKeysTests)
            set_target_properties(${target} PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
            target_link_libraries(${target} PRIVATE StartaEngineLib "-framework CoreGraphics")
            starta_apply_build_options(${target})
        endforeach()
    endif()
endif()
