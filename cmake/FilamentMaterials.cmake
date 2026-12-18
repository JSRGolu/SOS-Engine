function(sos_compile_material OUT_VAR MAT_FILE OUT_DIR)
    get_filename_component(_mat_name "${MAT_FILE}" NAME_WE)
    set(_out_file "${OUT_DIR}/${_mat_name}.filamat")
    if(WIN32)
        set(_mat_apis --api opengl --api vulkan)
    elseif(APPLE)
        set(_mat_apis --api metal --api opengl)
    else()
        set(_mat_apis --api opengl --api vulkan)
    endif()
    add_custom_command(
        OUTPUT "${_out_file}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${OUT_DIR}"
        COMMAND "${FILAMENT_MATC}" ${_mat_apis} --platform desktop -O -o "${_out_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${MAT_FILE}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${MAT_FILE}"
        COMMENT "Compiling Filament material ${_mat_name}.mat"
        VERBATIM
    )
    set(${OUT_VAR} "${_out_file}" PARENT_SCOPE)
endfunction()

function(sos_deploy_runtime_assets TARGET_NAME FILAMAT_FILES)
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${TARGET_NAME}>/materials"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets/fonts"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${FILAMAT_FILES} "$<TARGET_FILE_DIR:${TARGET_NAME}>/materials/"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts" "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets/fonts"
        VERBATIM
    )
endfunction()
