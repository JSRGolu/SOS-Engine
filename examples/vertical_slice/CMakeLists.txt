# SOS Engine v2 — Playable 3D Vertical-Slice Game ("Outpost Dawn")

add_executable(VerticalSliceGame
    src/main.cpp
    src/VerticalSliceScene.cpp
    src/Behaviors.cpp
)
target_include_directories(VerticalSliceGame PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(VerticalSliceGame PRIVATE SosEngineLib)
target_compile_definitions(VerticalSliceGame PRIVATE
    SOS_VERTICAL_SLICE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
)
sos_apply_build_options(VerticalSliceGame)
sos_deploy_runtime_assets(VerticalSliceGame "${SOS_ALL_FILAMAT}")
add_custom_target(VerticalSliceAssets ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:VerticalSliceGame>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:VerticalSliceGame>/assets"
    COMMENT "Syncing vertical_slice assets"
    VERBATIM
)
add_dependencies(VerticalSliceGame VerticalSliceAssets)

if(SOS_BUILD_EDITOR)
    add_sos_game_editor(VerticalSliceEditor SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Behaviors.cpp
    )
    add_dependencies(VerticalSliceEditor VerticalSliceAssets)
endif()

if(SOS_BUILD_TESTS AND SOS_BUILD_EDITOR)
    get_filename_component(_sos_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    add_executable(VerticalSliceTests
        tests/VerticalSliceTest.cpp
        src/VerticalSliceScene.cpp
        src/Behaviors.cpp
    )
    target_include_directories(VerticalSliceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(VerticalSliceTests PRIVATE SosEditorLib SosEngineLib)
    target_compile_definitions(VerticalSliceTests PRIVATE
        SOS_VERTICAL_SLICE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
        SOS_ENGINE_SOURCE_DIR="${_sos_engine_root}"
    )
    sos_apply_build_options(VerticalSliceTests)
    add_test(NAME SosVerticalSlice COMMAND VerticalSliceTests)
endif()
