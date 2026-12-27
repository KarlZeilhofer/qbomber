if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(civet
    URL https://codeload.github.com/civetweb/civetweb/tar.gz/refs/tags/v1.16
    URL_HASH SHA256=f0e471c1bf4e7804a6cfb41ea9d13e7d623b2bcc7bc1e2a4dd54951a24d60285
    SOURCE_SUBDIR qb-unused)
FetchContent_MakeAvailable(civet)
add_library(qb_http STATIC ${civet_SOURCE_DIR}/src/civetweb.c)
target_compile_definitions(qb_http PRIVATE NO_SSL NO_CGI NO_LUA USE_WEBSOCKET)
target_include_directories(qb_http PUBLIC ${civet_SOURCE_DIR}/include)
find_package(Threads REQUIRED)
target_link_libraries(qb_http PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(qb_http PRIVATE ws2_32)
endif()
target_sources(qbomber PRIVATE src/lan_web.cpp)
target_link_libraries(qbomber PRIVATE qb_http)
install(FILES "${civet_SOURCE_DIR}/LICENSE.md" DESTINATION . RENAME CivetWeb-LICENSE.md)
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/web" DESTINATION . OPTIONAL PATTERN "*.data" EXCLUDE PATTERN "arena.bmp" EXCLUDE)
FetchContent_Declare(qbz
    URL https://codeload.github.com/madler/zlib/tar.gz/refs/tags/v1.3.2
    URL_HASH SHA256=b99a0b86c0ba9360ec7e78c4f1e43b1cbdf1e6936c8fa0f6835c0cd694a495a1
    SOURCE_SUBDIR qb-unused)
FetchContent_MakeAvailable(qbz)
set(qbz_sources adler32.c crc32.c deflate.c trees.c zutil.c)
list(TRANSFORM qbz_sources PREPEND "${qbz_SOURCE_DIR}/")
add_library(qb_deflate STATIC ${qbz_sources})
target_include_directories(qb_deflate PUBLIC "${qbz_SOURCE_DIR}")
target_sources(qbomber PRIVATE src/release.cpp)
target_link_libraries(qbomber PRIVATE qb_deflate)
configure_file("${qbz_SOURCE_DIR}/LICENSE" web/zlib-LICENSE.txt COPYONLY)
configure_file("${civet_SOURCE_DIR}/LICENSE.md" CivetWeb-LICENSE.md COPYONLY)
configure_file(packaging/qbomber.desktop web/qbomber.desktop COPYONLY)
configure_file(packaging/qbomber.svg web/qbomber.svg COPYONLY)
configure_file(LICENSE LICENSE COPYONLY)
configure_file(README.md README.md COPYONLY)
set(VERSION "${PROJECT_VERSION}")
configure_file(web/play.html web/play.html @ONLY)
set(DEB "qbomber_${VERSION}_amd64.deb")
set(ZIP "QBomber-${VERSION}-Windows.zip")
configure_file(packaging/download.html.in web/index.html @ONLY)
configure_file(packaging/control.in web/control @ONLY)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(QB_WINDOWS_BUILD "${CMAKE_SOURCE_DIR}/build-win" CACHE PATH "Configured MinGW build")
    find_program(QB_EMXX em++ HINTS "$ENV{HOME}/.local/share/qbomber-sdk/upstream/emscripten")
    option(QB_FULL_LAN "Build the browser, Windows and Linux releases together" ON)
endif()
if(QB_FULL_LAN AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(NOT QB_EMXX OR NOT EXISTS "${QB_WINDOWS_BUILD}/CMakeCache.txt")
        message(FATAL_ERROR "Full LAN build requires em++ and a configured MinGW build in QB_WINDOWS_BUILD")
    endif()
    set(browser "${CMAKE_SOURCE_DIR}/build-web")
    file(GLOB browser_inputs CONFIGURE_DEPENDS src/*.hpp assets/*)
    add_custom_command(OUTPUT "${browser}/qbomber.js" "${browser}/qbomber.wasm" "${browser}/qbomber.data"
        COMMAND ${CMAKE_COMMAND} -E env "EMXX=${QB_EMXX}" "${CMAKE_SOURCE_DIR}/web/build.sh" "${browser}"
        DEPENDS web/build.sh web/play.html CMakeLists.txt src/main.cpp src/ui.cpp src/session.cpp src/game.cpp ${browser_inputs}
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
    add_custom_target(qb_lan_clients
        COMMAND ${CMAKE_COMMAND} --build "${QB_WINDOWS_BUILD}" --target qbomber --parallel 4
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${QB_WINDOWS_BUILD}/qbomber.exe" "${QB_WINDOWS_BUILD}/SDL2.dll" "${CMAKE_BINARY_DIR}/"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${browser}/qbomber.js" "${browser}/qbomber.wasm" "${browser}/qbomber.data" "${CMAKE_BINARY_DIR}/web/"
        DEPENDS "${browser}/qbomber.js" "${browser}/qbomber.wasm" "${browser}/qbomber.data"
        VERBATIM)
    add_dependencies(qbomber qb_lan_clients)
elseif(EXISTS "${CMAKE_SOURCE_DIR}/build-web/qbomber.wasm")
    foreach(file qbomber.wasm qbomber.js)
        configure_file("build-web/${file}" "web/${file}" COPYONLY)
    endforeach()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(qb_export EXCLUDE_FROM_ALL packaging/export.cpp src/release.cpp)
    target_compile_features(qb_export PRIVATE cxx_std_20)
    target_include_directories(qb_export PRIVATE src)
    target_compile_definitions(qb_export PRIVATE QB_VERSION="${PROJECT_VERSION}")
    target_link_libraries(qb_export PRIVATE qb_deflate)
    if(QB_FULL_LAN)
        add_custom_target(qb_downloads ALL
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/dist"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:qbomber>" "${QB_WINDOWS_BUILD}/qbomber"
            COMMAND qb_export "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}/dist"
            DEPENDS qb_export qb_assets
            VERBATIM)
    endif()
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/qbomber.exe" "${CMAKE_CURRENT_BINARY_DIR}/SDL2.dll" DESTINATION . OPTIONAL)
elseif(WIN32)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/qbomber" DESTINATION . OPTIONAL)
endif()
