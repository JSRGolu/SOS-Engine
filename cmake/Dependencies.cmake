include(FetchContent)

if(MSVC)
    cmake_policy(SET CMP0091 NEW)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
endif()

# ----------------------------------------------------------------------------
# 1. Google Filament Prebuilt SDK (v1.82.0)
# ----------------------------------------------------------------------------
set(SOS_FILAMENT_VERSION "v1.82.0" CACHE STRING "Google Filament prebuilt release tag")
set(SOS_FILAMENT_DIR "${CMAKE_BINARY_DIR}/_deps/filament" CACHE PATH "Path to Google Filament prebuilt SDK")

if(NOT EXISTS "${SOS_FILAMENT_DIR}/include/filament/Engine.h")
    if(WIN32)
        set(_fil_archive "filament-${SOS_FILAMENT_VERSION}-windows.tgz")
    elseif(APPLE)
        set(_fil_archive "filament-${SOS_FILAMENT_VERSION}-mac.tgz")
    else()
        set(_fil_archive "filament-${SOS_FILAMENT_VERSION}-linux.tgz")
    endif()
    set(_fil_url "https://github.com/google/filament/releases/download/${SOS_FILAMENT_VERSION}/${_fil_archive}")
    set(_fil_tgz "${CMAKE_BINARY_DIR}/_deps/${_fil_archive}")
    if(NOT EXISTS "${_fil_tgz}")
        message(STATUS "Downloading Google Filament ${SOS_FILAMENT_VERSION} from ${_fil_url}...")
        file(DOWNLOAD "${_fil_url}" "${_fil_tgz}" SHOW_PROGRESS STATUS _fil_dl_status)
        list(GET _fil_dl_status 0 _fil_dl_code)
        if(NOT _fil_dl_code EQUAL 0)
            message(FATAL_ERROR "Failed to download Filament: ${_fil_dl_status}")
        endif()
    endif()
    file(MAKE_DIRECTORY "${SOS_FILAMENT_DIR}")
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E tar xzf "${_fil_tgz}"
        WORKING_DIRECTORY "${SOS_FILAMENT_DIR}"
        RESULT_VARIABLE _fil_tar_res
    )
    if(NOT _fil_tar_res EQUAL 0)
        message(FATAL_ERROR "Failed to extract Filament archive: ${_fil_tgz}")
    endif()
endif()

if(WIN32)
    set(_fil_lib_rel "${SOS_FILAMENT_DIR}/lib/x86_64/md")
    set(_fil_lib_dbg "${SOS_FILAMENT_DIR}/lib/x86_64/mdd")
    set(FILAMENT_MATC "${SOS_FILAMENT_DIR}/bin/matc.exe" CACHE FILEPATH "Filament matc compiler" FORCE)
    set(FILAMENT_CMGEN "${SOS_FILAMENT_DIR}/bin/cmgen.exe" CACHE FILEPATH "Filament cmgen tool" FORCE)
    set(_fil_ext ".lib")
elseif(APPLE)
    set(_fil_lib_rel "${SOS_FILAMENT_DIR}/lib/universal")
    set(_fil_lib_dbg "${SOS_FILAMENT_DIR}/lib/universal")
    set(FILAMENT_MATC "${SOS_FILAMENT_DIR}/bin/matc" CACHE FILEPATH "Filament matc compiler" FORCE)
    set(FILAMENT_CMGEN "${SOS_FILAMENT_DIR}/bin/cmgen" CACHE FILEPATH "Filament cmgen tool" FORCE)
    set(_fil_ext ".a")
else()
    set(_fil_lib_rel "${SOS_FILAMENT_DIR}/lib/x86_64")
    set(_fil_lib_dbg "${SOS_FILAMENT_DIR}/lib/x86_64")
    set(FILAMENT_MATC "${SOS_FILAMENT_DIR}/bin/matc" CACHE FILEPATH "Filament matc compiler" FORCE)
    set(FILAMENT_CMGEN "${SOS_FILAMENT_DIR}/bin/cmgen" CACHE FILEPATH "Filament cmgen tool" FORCE)
    set(_fil_ext ".a")
endif()

function(_sos_add_filament_lib target_name lib_base)
    if(NOT TARGET ${target_name})
        add_library(${target_name} STATIC IMPORTED GLOBAL)
        set_target_properties(${target_name} PROPERTIES
            IMPORTED_LOCATION "${_fil_lib_rel}/${lib_base}${_fil_ext}"
            IMPORTED_LOCATION_DEBUG "${_fil_lib_dbg}/${lib_base}${_fil_ext}"
            IMPORTED_LOCATION_RELEASE "${_fil_lib_rel}/${lib_base}${_fil_ext}"
            IMPORTED_LOCATION_RELWITHDEBINFO "${_fil_lib_rel}/${lib_base}${_fil_ext}"
        )
    endif()
endfunction()

set(_fil_core_libs
    filament backend bluevk bluegl filabridge filaflat utils geometry
    smol-v ibl ibl-lite camutils shaders abseil zstd
)
set(_fil_gltf_libs
    gltfio gltfio_core dracodec uberzlib uberarchive stb ktxreader image
    mikktspace meshoptimizer basis_transcoder
)
set(_fil_ibl_libs filament-iblprefilter)

foreach(_l ${_fil_core_libs} ${_fil_gltf_libs} ${_fil_ibl_libs})
    if(WIN32)
        _sos_add_filament_lib(Filament::_${_l} "${_l}")
    else()
        _sos_add_filament_lib(Filament::_${_l} "lib${_l}")
    endif()
endforeach()

if(NOT TARGET Filament::Filament)
    add_library(Filament::Filament INTERFACE IMPORTED GLOBAL)
    target_include_directories(Filament::Filament INTERFACE "${SOS_FILAMENT_DIR}/include")
    foreach(_l ${_fil_core_libs})
        target_link_libraries(Filament::Filament INTERFACE Filament::_${_l})
    endforeach()
    if(WIN32)
        target_link_libraries(Filament::Filament INTERFACE opengl32 gdi32 user32 shell32 shlwapi ole32)
    elseif(APPLE)
        target_link_libraries(Filament::Filament INTERFACE
            "-framework Metal" "-framework QuartzCore" "-framework Cocoa"
            "-framework IOKit" "-framework CoreVideo")
    else()
        target_link_libraries(Filament::Filament INTERFACE ${CMAKE_DL_LIBS})
    endif()
endif()

if(NOT TARGET Filament::GltfIO)
    add_library(Filament::GltfIO INTERFACE IMPORTED GLOBAL)
    target_link_libraries(Filament::GltfIO INTERFACE Filament::Filament)
    foreach(_l ${_fil_gltf_libs})
        target_link_libraries(Filament::GltfIO INTERFACE Filament::_${_l})
    endforeach()
endif()

if(NOT TARGET Filament::IblPrefilter)
    add_library(Filament::IblPrefilter INTERFACE IMPORTED GLOBAL)
    target_link_libraries(Filament::IblPrefilter INTERFACE Filament::Filament Filament::_filament-iblprefilter)
endif()

# ----------------------------------------------------------------------------
# 2. SDL3 (Windowing, Input, Gamepads, Native File Dialogs)
# ----------------------------------------------------------------------------
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-3.2.8
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(SDL3)

# ----------------------------------------------------------------------------
# 3. Jolt Physics (MIT)
# ----------------------------------------------------------------------------
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE ON CACHE BOOL "" FORCE)
FetchContent_Declare(JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG        v5.2.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  Build)
FetchContent_MakeAvailable(JoltPhysics)

# ----------------------------------------------------------------------------
# 4. EnTT, GLM, nlohmann/json, spdlog
# ----------------------------------------------------------------------------
FetchContent_Declare(entt
    GIT_REPOSITORY https://github.com/skypjack/entt.git
    GIT_TAG        v3.14.0
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(entt)

set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.1
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(glm)

set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.11.3
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(nlohmann_json)

set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG        v1.15.0
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(spdlog)

# ----------------------------------------------------------------------------
# 5. Recast & Detour (3D Navigation)
# ----------------------------------------------------------------------------
set(RECASTNAVIGATION_DEMO OFF CACHE BOOL "" FORCE)
set(RECASTNAVIGATION_TESTS OFF CACHE BOOL "" FORCE)
set(RECASTNAVIGATION_EXAMPLES OFF CACHE BOOL "" FORCE)
set(_sos_prev_policy_ver "${CMAKE_POLICY_VERSION_MINIMUM}")
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
FetchContent_Declare(recastnavigation
    GIT_REPOSITORY https://github.com/recastnavigation/recastnavigation.git
    GIT_TAG        v1.6.0
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(recastnavigation)
if(_sos_prev_policy_ver)
    set(CMAKE_POLICY_VERSION_MINIMUM "${_sos_prev_policy_ver}")
else()
    unset(CMAKE_POLICY_VERSION_MINIMUM)
endif()

# ----------------------------------------------------------------------------
# 6. Tracy Profiler (Opt-In, OFF by default)
# ----------------------------------------------------------------------------
if(SOS_ENABLE_TRACY)
    set(TRACY_ENABLE ON CACHE BOOL "" FORCE)
    set(TRACY_ON_DEMAND ON CACHE BOOL "" FORCE)
    FetchContent_Declare(tracy
        GIT_REPOSITORY https://github.com/wolfpld/tracy.git
        GIT_TAG        v0.11.1
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(tracy)
endif()
