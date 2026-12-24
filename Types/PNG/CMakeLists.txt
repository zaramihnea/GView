include(type)
create_type(PNG)

if (NOT EMSCRIPTEN)
    find_package(PNG REQUIRED)
    find_package(ZLIB REQUIRED)
    target_include_directories(PNG PRIVATE ${PNG_INCLUDE_DIR} ${ZLIB_INCLUDE_DIR})
    target_link_libraries(PNG PRIVATE ${PNG_LIBRARIES} ${ZLIB_LIBRARIES})

    add_executable(PNGTests tests/tests_png.cpp src/PNGFile.cpp)
    target_include_directories(PNGTests PRIVATE include ../../GViewCore/include ${PNG_INCLUDE_DIR} ${ZLIB_INCLUDE_DIR})
    target_link_libraries(PNGTests PRIVATE GViewCore AppCUI ${PNG_LIBRARIES} ${ZLIB_LIBRARIES})
    set_target_properties(PNGTests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${GVIEW_BINARIES_OUT_DIR}"
        FOLDER "Types"
    )
    if (UNIX AND NOT APPLE)
        set_target_properties(PNGTests PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
    endif()
endif()
