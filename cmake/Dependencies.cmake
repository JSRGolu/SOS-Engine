include(FetchContent)

if(MSVC)
    cmake_policy(SET CMP0091 NEW)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
endif()

# ----------------------------------------------------------------------------
# 1. Google Filament Prebuilt SDK (v1.81.0)
# ----------------------------------------------------------------------------
set(SOS_FILAMENT_VERSION "v1.81.0" CACHE STRING "Google Filament prebuilt release tag")
set(SOS_FILAMENT_DIR "${CMAKE_BINARY_DIR}/_deps/filament" CACHE PATH "Path to Google Filament prebuilt SDK")
file(TO_CMAKE_PATH "${SOS_FILAMENT_DIR}" _sos_fil_dir_cmake)
get_filename_component(_sos_fil_dir_abs "${_sos_fil_dir_cmake}" ABSOLUTE)
set(SOS_FILAMENT_DIR "${_sos_fil_dir_abs}")

set(_fil_root "")
if(EXISTS "${SOS_FILAMENT_DIR}/include/filament/Engine.h")
    set(_fil_root "${SOS_FILAMENT_DIR}")
elseif(EXISTS "${SOS_FILAMENT_DIR}/filament/include/filament/Engine.h")
    set(_fil_root "${SOS_FILAMENT_DIR}/filament")
endif()

if(NOT _fil_root)
    if(WIN32)
        set(_fil_archive "filament-${SOS_FILAMENT_VERSION}-windows.tgz")
        set(_fil_sha256_v181 "c0181617a3056501fe9c987d1de99c9f112a5b27db3f8a155821eb613b25010e")
    elseif(APPLE)
        set(_fil_archive "filament-${SOS_FILAMENT_VERSION}-mac.tgz")
        set(_fil_sha256_v181 "dd4dd2db2a27b188e22aac7feb39e1dd06091c5131a42cc581cf8e6d8755cc1c")
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
        set(_fil_archive "filament-${SOS_FILAMENT_VERSION}-arm-linux.tgz")
        set(_fil_sha256_v181 "84cb4e69dca72829276eb52276dad7b77a9db9dffa5e3278b4ef04d5c82a4027")
    else()
        set(_fil_archive "filament-${SOS_FILAMENT_VERSION}-linux.tgz")
        set(_fil_sha256_v181 "ce4ee046c9ed7254448bca2a08fd25afce5481ec48d8c457391d19bfddda3a1f")
    endif()

    set(_fil_expected_hash "")
    if(SOS_FILAMENT_VERSION STREQUAL "v1.81.0")
        set(_fil_expected_hash "${_fil_sha256_v181}")
    elseif(DEFINED SOS_FILAMENT_SHA256 AND NOT "${SOS_FILAMENT_SHA256}" STREQUAL "")
        set(_fil_expected_hash "${SOS_FILAMENT_SHA256}")
    endif()

    set(_fil_url "https://github.com/google/filament/releases/download/${SOS_FILAMENT_VERSION}/${_fil_archive}")
    set(_fil_tgz "${CMAKE_BINARY_DIR}/_deps/${_fil_archive}")
    set(_fil_tgz_tmp "${_fil_tgz}.tmp")

    if(EXISTS "${_fil_tgz}" AND NOT "${_fil_expected_hash}" STREQUAL "")
        file(SHA256 "${_fil_tgz}" _fil_actual_hash)
        if(NOT _fil_actual_hash STREQUAL _fil_expected_hash)
            message(WARNING "Cached Filament archive ${_fil_tgz} SHA-256 mismatch; re-downloading.")
            file(REMOVE "${_fil_tgz}")
        endif()
    endif()

    if(NOT EXISTS "${_fil_tgz}")
        file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/_deps")
        file(REMOVE "${_fil_tgz_tmp}")
        message(STATUS "Downloading Google Filament ${SOS_FILAMENT_VERSION} from ${_fil_url}...")
        if(NOT "${_fil_expected_hash}" STREQUAL "")
            file(DOWNLOAD "${_fil_url}" "${_fil_tgz_tmp}"
                EXPECTED_HASH "SHA256=${_fil_expected_hash}"
                SHOW_PROGRESS
                STATUS _fil_dl_status)
        else()
            file(DOWNLOAD "${_fil_url}" "${_fil_tgz_tmp}"
                SHOW_PROGRESS
                STATUS _fil_dl_status)
        endif()
        list(GET _fil_dl_status 0 _fil_dl_code)
        if(NOT _fil_dl_code EQUAL 0)
            file(REMOVE "${_fil_tgz_tmp}")
            message(FATAL_ERROR "Failed to download Filament: ${_fil_dl_status}")
        endif()
        file(RENAME "${_fil_tgz_tmp}" "${_fil_tgz}")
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

    if(EXISTS "${SOS_FILAMENT_DIR}/include/filament/Engine.h")
        set(_fil_root "${SOS_FILAMENT_DIR}")
    elseif(EXISTS "${SOS_FILAMENT_DIR}/filament/include/filament/Engine.h")
        set(_fil_root "${SOS_FILAMENT_DIR}/filament")
    else()
        message(FATAL_ERROR "Filament headers not found under ${SOS_FILAMENT_DIR} after extraction")
    endif()
endif()

if(WIN32)
    set(_fil_lib_rel "${_fil_root}/lib/x86_64/md")
    set(_fil_lib_dbg "${_fil_root}/lib/x86_64/mdd")
    set(FILAMENT_MATC "${_fil_root}/bin/matc.exe" CACHE FILEPATH "Filament matc compiler" FORCE)
    set(FILAMENT_CMGEN "${_fil_root}/bin/cmgen.exe" CACHE FILEPATH "Filament cmgen tool" FORCE)
    set(_fil_ext ".lib")
elseif(APPLE)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64" AND EXISTS "${_fil_root}/lib/arm64")
        set(_fil_mac_lib "${_fil_root}/lib/arm64")
    elseif(EXISTS "${_fil_root}/lib/universal")
        set(_fil_mac_lib "${_fil_root}/lib/universal")
    elseif(EXISTS "${_fil_root}/lib/arm64")
        set(_fil_mac_lib "${_fil_root}/lib/arm64")
    elseif(EXISTS "${_fil_root}/lib/x86_64")
        set(_fil_mac_lib "${_fil_root}/lib/x86_64")
    else()
        message(FATAL_ERROR "Filament macOS libraries not found under ${_fil_root}/lib")
    endif()
    set(_fil_lib_rel "${_fil_mac_lib}")
    set(_fil_lib_dbg "${_fil_mac_lib}")
    set(FILAMENT_MATC "${_fil_root}/bin/matc" CACHE FILEPATH "Filament matc compiler" FORCE)
    set(FILAMENT_CMGEN "${_fil_root}/bin/cmgen" CACHE FILEPATH "Filament cmgen tool" FORCE)
    set(_fil_ext ".a")
else()
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
        if(EXISTS "${_fil_root}/lib/aarch64")
            set(_fil_linux_lib "${_fil_root}/lib/aarch64")
        elseif(EXISTS "${_fil_root}/lib/arm64")
            set(_fil_linux_lib "${_fil_root}/lib/arm64")
        else()
            message(FATAL_ERROR "Filament Linux ARM64 libraries not found under ${_fil_root}/lib")
        endif()
    else()
        set(_fil_linux_lib "${_fil_root}/lib/x86_64")
    endif()
    set(_fil_lib_rel "${_fil_linux_lib}")
    set(_fil_lib_dbg "${_fil_linux_lib}")
    set(FILAMENT_MATC "${_fil_root}/bin/matc" CACHE FILEPATH "Filament matc compiler" FORCE)
    set(FILAMENT_CMGEN "${_fil_root}/bin/cmgen" CACHE FILEPATH "Filament cmgen tool" FORCE)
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
    smol-v ibl ibl-lite camutils shaders
)
if(WIN32)
    if(EXISTS "${_fil_lib_rel}/webgpu_dawn${_fil_ext}")
        list(APPEND _fil_core_libs webgpu_dawn)
    endif()
else()
    if(EXISTS "${_fil_lib_rel}/libwebgpu_dawn${_fil_ext}")
        list(APPEND _fil_core_libs webgpu_dawn)
    endif()
endif()
list(APPEND _fil_core_libs abseil zstd)
# Note: SOS uses createUbershaderProvider (in gltfio_core), not JitShaderProvider (the sole object in libgltfio, which requires libfilamat).
set(_fil_gltf_libs
    gltfio_core dracodec uberzlib uberarchive stb ktxreader image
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
    target_include_directories(Filament::Filament INTERFACE "${_fil_root}/include")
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
        find_package(X11 QUIET)
        if(X11_FOUND)
            target_link_libraries(Filament::Filament INTERFACE ${X11_LIBRARIES})
        endif()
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
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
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
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
if(NOT SOS_NATIVE_CPU)
    set(USE_AVX512 OFF CACHE BOOL "" FORCE)
    set(USE_AVX2 OFF CACHE BOOL "" FORCE)
endif()
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE ON CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DISTRIBUTION ON CACHE BOOL "" FORCE)
FetchContent_Declare(JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG        v5.2.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  Build)
FetchContent_MakeAvailable(JoltPhysics)
if(SOS_ENABLE_TSAN AND NOT MSVC AND TARGET Jolt)
    target_compile_options(Jolt PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
endif()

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
if(SOS_ENABLE_TSAN AND NOT MSVC AND TARGET spdlog)
    target_compile_options(spdlog PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
endif()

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
