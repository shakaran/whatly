# whisper.cpp built as one static library, for the CPU only. See README.md.
set(GGML ${CMAKE_CURRENT_SOURCE_DIR}/ggml)
set(CPU ${GGML}/ggml-cpu)

set(CPU_SOURCES
    ${CPU}/ggml-cpu.c ${CPU}/ggml-cpu.cpp ${CPU}/repack.cpp ${CPU}/hbm.cpp
    ${CPU}/quants.c ${CPU}/traits.cpp ${CPU}/amx/amx.cpp ${CPU}/amx/mmq.cpp
    ${CPU}/tiled/tiled.cpp ${CPU}/tiled/tiled-kernel.cpp ${CPU}/binary-ops.cpp
    ${CPU}/unary-ops.cpp ${CPU}/vec.cpp ${CPU}/ops.cpp ${CPU}/llamafile/sgemm.cpp)
if(WHATLY_WHISPER_ARCH STREQUAL "x86")
    list(APPEND CPU_SOURCES ${CPU}/arch/x86/quants.c ${CPU}/arch/x86/repack.cpp)
else()
    list(APPEND CPU_SOURCES ${CPU}/arch/arm/quants.c ${CPU}/arch/arm/repack.cpp)
endif()

add_library(whatly-whisper STATIC
    whisper.cpp no-aneforge.cpp
    ${GGML}/ggml.c ${GGML}/ggml.cpp ${GGML}/ggml-alloc.c ${GGML}/ggml-backend.cpp
    ${GGML}/ggml-backend-meta.cpp ${GGML}/ggml-backend-reg.cpp
    ${GGML}/ggml-backend-dl.cpp ${GGML}/ggml-opt.cpp ${GGML}/ggml-quants.c
    ${GGML}/ggml-threading.cpp ${GGML}/gguf.cpp
    ${CPU_SOURCES})

target_include_directories(whatly-whisper
    PUBLIC include
    PRIVATE . ${GGML} ${CPU})
target_compile_features(whatly-whisper PRIVATE c_std_11 cxx_std_17)
target_compile_definitions(whatly-whisper PRIVATE
    WHISPER_VERSION="1.9.6" GGML_SCHED_MAX_COPIES=4 GGML_USE_CPU
    GGML_USE_LLAMAFILE GGML_USE_CPU_REPACK)
set_target_properties(whatly-whisper PROPERTIES
    AUTOMOC OFF AUTOUIC OFF AUTORCC OFF POSITION_INDEPENDENT_CODE ON)

find_package(Threads REQUIRED)
target_link_libraries(whatly-whisper PRIVATE Threads::Threads ${CMAKE_DL_LIBS})

if(APPLE)
    target_compile_definitions(whatly-whisper PRIVATE _DARWIN_C_SOURCE)
elseif(WIN32)
    target_compile_definitions(whatly-whisper PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(whatly-whisper PRIVATE advapi32)
else()
    target_compile_definitions(whatly-whisper PRIVATE _GNU_SOURCE)
endif()

if(MSVC)
    target_compile_options(whatly-whisper PRIVATE /utf-8 /bigobj /w)
else()
    target_compile_options(whatly-whisper PRIVATE -w) # not our warnings to fix
endif()
# Without optimisation it takes minutes for a few seconds of speech.
if(NOT MSVC)
    target_compile_options(whatly-whisper PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()

# Processors since about 2013. Transcriber::supported() asks before using it, but
# the other files have code that runs when Whatly starts, on any processor: only
# these may have the options. tools/check_startup_cpu.sh looks for mistakes.
if(WHATLY_WHISPER_ARCH STREQUAL "x86")
    if(MSVC)
        set(ARCH_FLAGS /arch:AVX2)
        set(ARCH_DEFS GGML_AVX2 GGML_FMA GGML_F16C __BMI2__ GGML_BMI2)
    else()
        set(ARCH_FLAGS -msse4.2 -mf16c -mfma -mbmi2 -mavx -mavx2)
        set(ARCH_DEFS GGML_SSE42 GGML_F16C GGML_FMA GGML_BMI2 GGML_AVX GGML_AVX2)
    endif()
    set_source_files_properties(${CPU_SOURCES} PROPERTIES
        COMPILE_OPTIONS "${ARCH_FLAGS}" COMPILE_DEFINITIONS "${ARCH_DEFS}")
endif()
