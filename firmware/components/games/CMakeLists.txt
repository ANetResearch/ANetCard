# The games of the card (YaKa v4.0 and the development board). Nothing in here knows the hardware: host/ builds the same files on a computer.
if(IDF_TARGET STREQUAL "esp32c6")
    idf_component_register(INCLUDE_DIRS "include")
    return()
endif()
file(GLOB_RECURSE sources "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc")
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
