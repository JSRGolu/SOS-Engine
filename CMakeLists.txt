cmake_minimum_required(VERSION 3.24)
project(SosEngineCore VERSION 1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(APPLE)
    enable_language(OBJCXX)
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

set(_sos_linux_libcxx_active OFF)
set(_sos_linux_libcxx_link_flags "-stdlib=libc++ -lc++abi")
if(UNIX AND NOT APPLE)
    option(SOS_LINUX_USE_LIBCXX "Use libc++ on Linux to match Filament prebuilt ABI" ON)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        if(SOS_LINUX_USE_LIBCXX)
            set(_sos_linux_libcxx_active ON)
            if(NOT CMAKE_CXX_FLAGS MATCHES "-stdlib=libc\\+\\+")
                string(APPEND CMAKE_CXX_FLAGS " -stdlib=libc++")
                if(NOT PROJECT_IS_TOP_LEVEL)
                    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}" PARENT_SCOPE)
                endif()
            endif()
            if(SOS_ENABLE_ASAN OR SOS_ENABLE_UBSAN)
                execute_process(
                    COMMAND "${CMAKE_CXX_COMPILER}" -stdlib=libc++ -print-file-name=libc++.a
                    OUTPUT_VARIABLE _sos_libcxx_a
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET)
                execute_process(
                    COMMAND "${CMAKE_CXX_COMPILER}" -stdlib=libc++ -print-file-name=libc++abi.a
                    OUTPUT_VARIABLE _sos_libcxxabi_a
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET)
                if(EXISTS "${_sos_libcxx_a}" AND EXISTS "${_sos_libcxxabi_a}")
                    set(_sos_linux_libcxx_link_flags "-stdlib=libc++ -static-libstdc++ -Wl,--push-state,-Bstatic -lc++ -lc++abi -Wl,--pop-state")
                endif()
            endif()
            foreach(_link_var CMAKE_EXE_LINKER_FLAGS CMAKE_SHARED_LINKER_FLAGS CMAKE_MODULE_LINKER_FLAGS)
                if(NOT ${_link_var} MATCHES "-stdlib=libc\\+\\+")
                    string(APPEND ${_link_var} " ${_sos_linux_libcxx_link_flags}")
                    if(NOT PROJECT_IS_TOP_LEVEL)
                        set(${_link_var} "${${_link_var}}" PARENT_SCOPE)
                    endif()
                endif()
            endforeach()
        endif()
    else()
        message(WARNING "Filament Linux prebuilt archives require Clang + libc++ (std::__1). Configuring with ${CMAKE_CXX_COMPILER_ID} may fail to link Filament targets; pass -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++.")
    endif()
endif()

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
            set(_san_extra "")
            if(SOS_ENABLE_UBSAN AND (APPLE OR target MATCHES "^(SosEngineLib|SosEngineLinkTests|SosGpuTests|SosEditor|SosRuntime|SosAudioTests|VerticalSliceTests|VerticalSliceGame|VerticalSliceEditor)$"))
                # Prebuilt Filament archives (Linux & macOS) are compiled with -fno-rtti,
                # so virtual calls/destructors across the Filament ABI (e.g. gltfio::TextureProvider
                # and macOS weak libc++ stream vtables) lack RTTI slots checked by -fsanitize=vptr.
                list(APPEND _san_extra -fno-sanitize=vptr)
            endif()
            target_compile_options(${target} PRIVATE -fsanitize=${_san_csv} ${_san_extra} -fno-omit-frame-pointer -fno-sanitize-recover=all)
            target_link_options(${target} PRIVATE -fsanitize=${_san_csv} ${_san_extra})
        endif()
    endif()
    if(_sos_ipo_supported)
        set_property(TARGET ${target} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        set_property(TARGET ${target} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
    endif()
endfunction()

find_package(Threads REQUIRED)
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
    materials/sos_wireframe.mat
    materials/sos_debug_line.mat
    materials/sos_debug_line_xray.mat)
    sos_compile_material(_mat_out "${_mat_file}" "${CMAKE_BINARY_DIR}/materials")
    list(APPEND SOS_ALL_FILAMAT "${_mat_out}")
endforeach()
add_custom_target(SosMaterials DEPENDS ${SOS_ALL_FILAMAT})
set_target_properties(SosMaterials PROPERTIES SOS_FILAMAT_FILES "${SOS_ALL_FILAMAT}")
set(SOS_ALL_FILAMAT "${SOS_ALL_FILAMAT}" CACHE INTERNAL "Compiled SOS Filament materials")
if(NOT PROJECT_IS_TOP_LEVEL)
    set(SOS_ALL_FILAMAT "${SOS_ALL_FILAMAT}" PARENT_SCOPE)
endif()

add_library(SosCore STATIC
    src/core/Log.cpp
    src/core/EventQueue.cpp src/core/SeedRouter.cpp src/core/WorldState.cpp
    src/pcg/BiomeType.cpp src/pcg/Noise.cpp src/pcg/BiomeGenerator.cpp src/pcg/TerrainGenerator.cpp
    src/pcg/CaveGenerator.cpp src/pcg/StructureGenerator.cpp src/pcg/FloraScatter.cpp
    src/pcg/Compositor.cpp src/pcg/TemporalEngine.cpp src/world/ChunkStreamer.cpp
    src/mesh/MarchingCubes.cpp src/mesh/ChunkMesher.cpp
    src/physics/JoltWorld.cpp src/physics/JoltDebugDraw.cpp
    src/render/Camera.cpp)
target_sources(SosCore PRIVATE
    src/scene/Scene.cpp src/scene/SceneManager.cpp src/scene/Entity.cpp
    src/scene/TransformComponent.cpp src/scene/ProceduralWorld.cpp src/scene/AnimationPlayer.cpp
    src/scene/SceneAudio.cpp src/scene/ParticleSystem.cpp src/scene/TimeOfDay.cpp
    src/scene/TerrainAsset.cpp src/scene/ScriptBehavior.cpp src/scene/BehaviorRegistry.cpp
    src/scene/SceneSerializer.cpp
    src/ai/NavMesh.cpp
    src/assets/TextureLoader.cpp src/assets/FontLoader.cpp src/assets/ModelAsset.cpp src/assets/ObjLoader.cpp src/assets/GltfLoader.cpp
    src/mesh/PrimitiveFactory.cpp
    src/render/CameraRig.cpp src/render/DebugDraw.cpp
    src/game/HudCanvas.cpp src/game/UiContext.cpp
    src/game/ui/UiLayout.cpp src/game/ui/UiWidgets.cpp src/game/ui/UiTextInput.cpp
    src/game/UiDockLayout.cpp src/game/UiDocument.cpp
    src/game/DataDrivenScene.cpp src/game/SettingsMenu.cpp src/game/SettingsCodec.cpp src/input/InputMap.cpp)
target_compile_features(SosCore PUBLIC cxx_std_20)
target_include_directories(SosCore PUBLIC include)
target_include_directories(SosCore SYSTEM PRIVATE third_party)
target_link_libraries(SosCore
    PUBLIC Threads::Threads EnTT::EnTT glm::glm nlohmann_json::nlohmann_json Jolt
    PRIVATE spdlog::spdlog Recast Detour DetourCrowd)
if(_sos_linux_libcxx_active)
    target_compile_options(SosCore PUBLIC -stdlib=libc++)
    if(SOS_ENABLE_ASAN OR SOS_ENABLE_UBSAN)
        if(EXISTS "${_sos_libcxx_a}" AND EXISTS "${_sos_libcxxabi_a}")
            target_link_libraries(SosCore PUBLIC "${_sos_libcxx_a}" "${_sos_libcxxabi_a}")
        endif()
        separate_arguments(_sos_libcxx_link_list UNIX_COMMAND "${_sos_linux_libcxx_link_flags}")
        target_link_options(SosCore PUBLIC ${_sos_libcxx_link_list})
    else()
        target_link_options(SosCore PUBLIC -stdlib=libc++ -lc++abi)
    endif()
endif()
if(SOS_ENABLE_TRACY)
    target_link_libraries(SosCore PUBLIC Tracy::TracyClient)
endif()
sos_apply_build_options(SosCore)

add_library(SosEngineLib STATIC
    src/audio/AudioEngine.cpp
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
target_include_directories(SosEngineLib SYSTEM PRIVATE third_party/miniaudio)
target_link_libraries(SosEngineLib PUBLIC
    SosCore
    SDL3::SDL3-static
    Filament::Filament
    Filament::GltfIO
    Filament::IblPrefilter)
sos_apply_build_options(SosEngineLib)

if(WIN32)
    target_compile_definitions(SosEngineLib PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(SosEngineLib PUBLIC ole32)
endif()
if(APPLE)
    set_target_properties(SosEngineLib PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
    target_link_libraries(SosEngineLib PUBLIC "-framework AppKit" "-framework AudioToolbox")
else()
    if(NOT WIN32)
        target_link_libraries(SosEngineLib PUBLIC ${CMAKE_DL_LIBS})
    endif()
endif()

function(add_sos_game_editor TARGET_NAME)
    cmake_parse_arguments(ARG "" "" "SOURCES" ${ARGN})
    if(NOT TARGET SosEditorLib)
        message(FATAL_ERROR "add_sos_game_editor(${TARGET_NAME}) requires SOS_BUILD_EDITOR=ON")
    endif()
    set(_sos_root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    add_executable(${TARGET_NAME}
        "${_sos_root}/editor/src/main.cpp"
        "${_sos_root}/editor/src/EditorApp.cpp"
        ${ARG_SOURCES})
    if(WIN32)
        target_sources(${TARGET_NAME} PRIVATE "${_sos_root}/editor/src/FileDialogWin.cpp")
        target_link_libraries(${TARGET_NAME} PRIVATE comdlg32)
    elseif(APPLE)
        set_source_files_properties("${_sos_root}/editor/src/FileDialogMac.mm" PROPERTIES
            COMPILE_OPTIONS "-fobjc-arc")
        target_sources(${TARGET_NAME} PRIVATE "${_sos_root}/editor/src/FileDialogMac.mm")
    else()
        target_sources(${TARGET_NAME} PRIVATE "${_sos_root}/editor/src/FileDialogSdl.cpp")
    endif()
    target_include_directories(${TARGET_NAME} PRIVATE "${_sos_root}/editor/src")
    target_link_libraries(${TARGET_NAME} PRIVATE SosEditorLib SosEngineLib)
    sos_apply_build_options(${TARGET_NAME})
    sos_deploy_runtime_assets(${TARGET_NAME} "${SOS_ALL_FILAMAT}")
endfunction()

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
        editor/src/EditorPanels.cpp
        editor/src/panels/MenuAndToolbarPanel.cpp
        editor/src/panels/HierarchyPanel.cpp
        editor/src/panels/ViewportPanel.cpp
        editor/src/panels/InspectorPanel.cpp
        editor/src/panels/InspectorComponents.cpp
        editor/src/panels/AssetBrowserPanel.cpp
        editor/src/panels/TerrainPanel.cpp
        editor/src/panels/UiDesignerPanel.cpp
        editor/src/panels/SceneSettingsPanel.cpp
        editor/src/panels/EffectsPanel.cpp)
    target_include_directories(SosEditorLib PUBLIC editor/include)
    target_link_libraries(SosEditorLib PUBLIC SosCore)
    sos_apply_build_options(SosEditorLib)

    add_sos_game_editor(SosEditor)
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
    target_link_libraries(SosSimulationTests PRIVATE SosCore)
    sos_apply_build_options(SosSimulationTests)
    add_test(NAME SosSimulation COMMAND SosSimulationTests)

    add_executable(SosSceneTests tests/SceneTests.cpp)
    target_link_libraries(SosSceneTests PRIVATE SosCore)
    sos_apply_build_options(SosSceneTests)
    add_test(NAME SosScenes COMMAND SosSceneTests)

    add_executable(SosPhysicsTests tests/PhysicsTests.cpp)
    target_link_libraries(SosPhysicsTests PRIVATE SosCore)
    sos_apply_build_options(SosPhysicsTests)
    add_test(NAME SosPhysics COMMAND SosPhysicsTests)

    add_executable(SosAudioTests tests/AudioTests.cpp)
    target_link_libraries(SosAudioTests PRIVATE SosEngineLib)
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
    if(APPLE)
        target_compile_definitions(SosGpuTests PRIVATE GL_SILENCE_DEPRECATION)
    endif()
endif()

option(SOS_BUILD_EXAMPLES "Build example games" ON)
if(SOS_BUILD_EXAMPLES)
    add_subdirectory(examples/vertical_slice)
endif()

