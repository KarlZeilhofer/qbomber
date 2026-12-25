# The Windows DLL is redistributable under SDL's zlib license.
find_program(SDL_DLLTOOL NAMES x86_64-w64-mingw32-dlltool REQUIRED)
execute_process(COMMAND ${CMAKE_OBJDUMP} -p "${QBOMBER_SDL_DLL}"
    OUTPUT_VARIABLE sdl_exports COMMAND_ERROR_IS_FATAL ANY)
string(REGEX MATCHALL "\\[[ ]*[0-9]+\\][ \t]+SDL_[A-Za-z0-9_]+" sdl_entries "${sdl_exports}")
if(NOT sdl_entries)
    message(FATAL_ERROR "No SDL2 exports found in ${QBOMBER_SDL_DLL}")
endif()
set(sdl_def "${CMAKE_CURRENT_BINARY_DIR}/SDL2.def")
set(sdl_import "${CMAKE_CURRENT_BINARY_DIR}/libSDL2.dll.a")
file(WRITE "${sdl_def}" "LIBRARY SDL2.dll\nEXPORTS\n")
foreach(entry IN LISTS sdl_entries)
    string(REGEX MATCH "SDL_[A-Za-z0-9_]+$" symbol "${entry}")
    file(APPEND "${sdl_def}" "${symbol}\n")
endforeach()
execute_process(COMMAND "${SDL_DLLTOOL}" -d "${sdl_def}" -l "${sdl_import}"
    COMMAND_ERROR_IS_FATAL ANY)
add_library(SDL2::SDL2 SHARED IMPORTED)
set_target_properties(SDL2::SDL2 PROPERTIES IMPORTED_IMPLIB "${sdl_import}"
    IMPORTED_LOCATION "${QBOMBER_SDL_DLL}" INTERFACE_INCLUDE_DIRECTORIES "${QBOMBER_SDL_HEADERS}")
