function(sos_compile_material OUT_VAR MAT_FILE OUT_DIR)
    get_filename_component(_mat_name "${MAT_FILE}" NAME_WE)
    if(IS_ABSOLUTE "${MAT_FILE}")
        set(_mat_src "${MAT_FILE}")
    else()
        set(_mat_src "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../${MAT_FILE}")
    endif()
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
        COMMAND "${FILAMENT_MATC}" ${_mat_apis} --platform desktop -O -o "${_out_file}" "${_mat_src}"
        DEPENDS "${_mat_src}"
        COMMENT "Compiling Filament material ${_mat_name}.mat"
        VERBATIM
    )
    set(${OUT_VAR} "${_out_file}" PARENT_SCOPE)
endfunction()

function(sos_deploy_runtime_assets TARGET_NAME)
    set(_filamat_files ${ARGN})
    if(NOT _filamat_files)
        if(SOS_ALL_FILAMAT)
            set(_filamat_files ${SOS_ALL_FILAMAT})
        elseif(TARGET SosMaterials)
            get_target_property(_filamat_files SosMaterials SOS_FILAMAT_FILES)
        endif()
    endif()
    if(TARGET SosMaterials)
        add_dependencies(${TARGET_NAME} SosMaterials)
    endif()
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${TARGET_NAME}>/materials"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets/fonts"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_filamat_files} "$<TARGET_FILE_DIR:${TARGET_NAME}>/materials/"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../assets/fonts" "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets/fonts"
        VERBATIM
    )
endfunction()
