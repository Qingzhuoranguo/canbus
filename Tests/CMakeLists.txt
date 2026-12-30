file(GLOB SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
)

foreach(SOURCE IN LISTS SOURCES)
    get_filename_component(TARGET ${SOURCE} NAME_WE)

    add_executable(${TARGET} ${SOURCE})

    target_link_libraries(${TARGET} PRIVATE
        cankit
    )
endforeach()