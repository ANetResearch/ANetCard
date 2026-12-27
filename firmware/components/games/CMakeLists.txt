# The games of the card (YaKa v4.0 and the development board). Nothing in here knows the hardware: host/ builds the same files on a computer.
if(IDF_TARGET STREQUAL "esp32c6")
    # One of them, "Tidings", as the pocket edition: the same rules and painters, one water, and its content in the program (src/angler/edition.h, docs/pocket.md).
    # What it does not call the linker leaves out.
    file(GLOB pocket "${CMAKE_CURRENT_SOURCE_DIR}/src/angler/*.cc" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc")
    list(FILTER pocket EXCLUDE REGEX "/(tidings|jump|arcade|shelf)\\.cc$")
    idf_component_register(SRCS ${pocket} INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "src" PRIV_REQUIRES heap esp_partition spi_flash hal soc EMBED_FILES "content/tidepock.pak")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TIDE_POCKET=1)
    # The main task of this card has 6 KB of stack, and the pages call each other several levels deep on it
    file(GLOB pocket RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/src/angler/*.cc")
    set_source_files_properties(${pocket} PROPERTIES COMPILE_OPTIONS "-Wframe-larger-than=1000")
    target_compile_options(${COMPONENT_LIB} PRIVATE -Os -Wno-misleading-indentation -Wno-format-truncation -include ${CMAKE_CURRENT_SOURCE_DIR}/src/angler/pocket_math.h)
    return()
endif()
file(GLOB_RECURSE sources "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc")
list(FILTER sources EXCLUDE REGEX "/src/(angler/pocket|angler/pocket_math|pocket_sound)\\.cc$")
if(NOT CONFIG_GAMES_WEB)
    list(FILTER sources EXCLUDE REGEX "/src/(small|run|quiet|palace)/")
endif()
idf_component_register(SRCS ${sources} INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "src" PRIV_REQUIRES heap esp_partition)
target_compile_definitions(${COMPONENT_LIB} PRIVATE GAMES_WITH_EXTRA=1 $<$<BOOL:${CONFIG_GAMES_WEB}>:GAMES_WITH_WEB=1> $<$<BOOL:${CONFIG_GAMES_JUMP}>:GAMES_JUMP=1>)
# "Tidings" is large, and little of it is drawn sixty times a second: small rather than fast, but for the globe, which reckons every pixel
file(GLOB tidings RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/src/angler/*.cc")
# Its pages call each other several levels deep on the stack of the main task (8 KB): no function may take more than 1,000 bytes of it
set_source_files_properties(${tidings} PROPERTIES COMPILE_OPTIONS "-Wframe-larger-than=1000")
list(FILTER tidings EXCLUDE REGEX "/globe\\.cc$")
set_source_files_properties(${tidings} PROPERTIES COMPILE_OPTIONS "-Os;-Wframe-larger-than=1000")
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-misleading-indentation -Wno-format-truncation)
