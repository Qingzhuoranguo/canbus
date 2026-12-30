cmake_minimum_required(VERSION 3.12)

project(cankit VERSION 1.0.0 LANGUAGES CXX)

find_package(Threads REQUIRED)

file(GLOB SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

add_library(cankit SHARED ${SOURCES})

target_include_directories(cankit PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)


target_link_libraries(cankit PRIVATE
    Threads::Threads
)

add_subdirectory(Tests)