# Poisk-1 emulator core, compiled in place from ../../../core (not copied).
set(CORE_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../core")
get_filename_component(CORE_DIR "${CORE_DIR}" ABSOLUTE)

idf_component_register(
    SRCS "${CORE_DIR}/cpu8088.c"
         "${CORE_DIR}/machine.c"
         "${CORE_DIR}/devices.c"
         "${CORE_DIR}/video.c"
         "${CORE_DIR}/cards.c"
         "${CORE_DIR}/keymap.c"
         "${CORE_DIR}/svc.c"
         "poisk_alloc.c"
    INCLUDE_DIRS "${CORE_DIR}" "."
    REQUIRES esp_common heap log)

# Same warning set as the host Makefile.
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu99 -Wall -Wextra -Wno-unused-parameter)
# cpu_run sits in IRAM: -O3 makes it 85 KB, -O2 52 KB (internal RAM is the
# scarce resource, see README). -DPOISK_CPU_O3=ON to compare speed on the bench.
option(POISK_CPU_O3 "Build cpu8088.c with -O3" OFF)
if(POISK_CPU_O3)
    set(CPU_OPT "-O3")
else()
    set(CPU_OPT "-O2")
endif()
set_source_files_properties("${CORE_DIR}/cpu8088.c" PROPERTIES COMPILE_OPTIONS "${CPU_OPT}")
set_source_files_properties("${CORE_DIR}/video.c" PROPERTIES COMPILE_OPTIONS "-O3")

# Heap placement (perf.md 3.1): machine.c's calloc/malloc go to poisk_alloc.c.
set_source_files_properties("${CORE_DIR}/machine.c"
    PROPERTIES COMPILE_DEFINITIONS "calloc=poisk_calloc;malloc=poisk_malloc")

# Speaker event ring: 256 x 16 B instead of 64 KB, so struct Machine fits internal RAM.
target_compile_definitions(${COMPONENT_LIB} PUBLIC SPK_RING=256)
