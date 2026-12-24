cmake_minimum_required(VERSION 3.24)
project(ClarusNVDA LANGUAGES C RC)

if(NOT CMAKE_C_COMPILER_ID STREQUAL "MSVC" OR NOT CMAKE_VS_PLATFORM_NAME STREQUAL "x64")
    message(FATAL_ERROR "Configure with the Visual Studio generator and -A x64.")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options($<$<COMPILE_LANGUAGE:C>:/utf-8> $<$<COMPILE_LANGUAGE:C>:/experimental:c11atomics>)
add_compile_definitions(WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(gen "${CMAKE_CURRENT_BINARY_DIR}/gen")
file(MAKE_DIRECTORY "${gen}")
include_directories("${root}/include" "${root}/src" "${root}/port/win32" "${gen}")

file(GLOB datac_sources CONFIGURE_DEPENDS "${root}/tools/datac/*.c")
file(GLOB kinds CONFIGURE_DEPENDS "${root}/tools/datac/kind_*.c")
set(kind_list "")
foreach(kind IN LISTS kinds)
    get_filename_component(name "${kind}" NAME_WE)
    string(REGEX REPLACE "^kind_" "" name "${name}")
    string(APPEND kind_list "CLARUS_DATAC_KIND(${name})\n")
endforeach()
file(CONFIGURE OUTPUT "${gen}/datac_kinds.inc" CONTENT "${kind_list}")

file(GLOB pack_sources CONFIGURE_DEPENDS "${root}/src/pack/*.c")
add_executable(clarus-datac ${datac_sources} ${pack_sources}
    "${root}/src/model/feat_schema.c" "${root}/src/seam/frame.c"
    "${root}/src/base/base.c" "${root}/src/base/arena.c"
    "${root}/src/base/fixed.c" "${root}/src/base/fxmath.c" "${root}/src/base/scratch.c")

target_compile_definitions(clarus-datac PRIVATE CLARUS_HOST_TOOL)

set(generated)
foreach(name IN ITEMS pitch synth units wide cues affixes delivery)
    set(inputs)
    if(name STREQUAL "cues" OR name STREQUAL "affixes")
        set(inputs "${root}/lang/en/data/${name}.rules")
    elseif(name STREQUAL "delivery")
        set(inputs "${root}/lang/enus/data/phones.tsv" "${root}/lang/enus/delivery.rules")
    endif()
    add_executable(gen_${name} "${root}/tools/gen/gen_${name}.c")
    target_compile_definitions(gen_${name} PRIVATE CLARUS_HOST_TOOL)
    set(output "${gen}/gen_${name}.c")
    add_custom_command(OUTPUT "${output}"
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/package.py"
            capture "${output}" "$<TARGET_FILE:gen_${name}>" ${inputs}
        DEPENDS gen_${name} package.py ${inputs} VERBATIM)
    list(APPEND generated "${output}")
endforeach()

set(languages enus engb dede eses esus frfr frca itit plpl jajp fifi ptbr kokr zhcn zhtw)
set(registry "#include \"lang/lang.h\"\n")
set(entries "")
set(packs)
set(bundle_args)
file(GLOB notice_sources CONFIGURE_DEPENDS "${root}/notices/*.txt" "${root}/notices/cite/*.txt")
foreach(language IN LISTS languages)
    set(module "${root}/lang/${language}/module.zon")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${module}")
    file(STRINGS "${module}" shared REGEX "^[ 	]*[.]shared[ 	]*=")
    if(NOT shared MATCHES [=[^[ 	]*[.]shared[ 	]*=[ 	]*[.][{][ 	]*"([a-z]+)"[ 	]*,?[ 	]*[}]]=])
        message(FATAL_ERROR "Expected one shared language family in ${module}")
    endif()
    list(APPEND source_dirs "${root}/lang/${language}/src" "${root}/lang/${CMAKE_MATCH_1}/src")
    file(GLOB data CONFIGURE_DEPENDS "${root}/lang/${language}/data/*.tsv"
        "${root}/lang/${language}/data/*.dict" "${root}/lang/${language}/data/*.rules"
        "${root}/lang/${language}/data/*.layout")
    list(PREPEND data "${root}/lang/voice.rules")
    if(language STREQUAL "enus" OR language STREQUAL "engb")
        list(APPEND data "${root}/lang/en/verbs.rules")
    endif()
    set(pack "${gen}/${language}.pack")
    add_custom_command(OUTPUT "${pack}" COMMAND clarus-datac --root "${root}" --fuse-rules -o "${pack}" ${data}
        COMMAND clarus-datac --audit-rules "${pack}"
        DEPENDS clarus-datac ${data} ${notice_sources} VERBATIM)
    list(APPEND packs "${pack}")
    list(APPEND bundle_args "${language}=${pack}")
    string(APPEND registry "extern const clarus_lang clarus_lang_${language};\n")
    string(APPEND entries "    &clarus_lang_${language},\n")
endforeach()
list(LENGTH languages count)
string(APPEND registry "const clarus_lang *const clarus_lang_registry[] = {\n${entries}    0\n};\n")
string(APPEND registry "const int clarus_lang_registry_count = ${count};\n")
file(CONFIGURE OUTPUT "${gen}/lang_registry.c" CONTENT "${registry}")
add_custom_command(OUTPUT "${gen}/packs_bundle.c"
    COMMAND clarus-datac --bundle -o "${gen}/packs_bundle.c" ${bundle_args}
    DEPENDS clarus-datac ${packs} VERBATIM)

foreach(dir IN ITEMS base seam synth resample pack units utt lang text model ssml engine)
    list(APPEND source_dirs "${root}/src/${dir}")
endforeach()
list(APPEND source_dirs "${root}/lang/plpl/model")
list(REMOVE_DUPLICATES source_dirs)
foreach(dir IN LISTS source_dirs)
    file(GLOB sources CONFIGURE_DEPENDS "${dir}/*.c")
    list(APPEND library_sources ${sources})
endforeach()
# The host tool probes the same engine and embedded data that go into eci.dll.
add_library(clarus-core OBJECT ${library_sources} ${generated}
    "${gen}/lang_registry.c" "${gen}/packs_bundle.c"
    "${root}/port/win32/thread_win32.c" "${root}/port/win32/low32_win32.c")
target_compile_definitions(clarus-core PUBLIC CLARUS_RULE_VM CLARUS_POLISH)
foreach(dir IN LISTS source_dirs)
    if(dir MATCHES "/lang/.*/src$")
        target_include_directories(clarus-core PRIVATE "${dir}")
    endif()
endforeach()

add_executable(clarus-catalog "${root}/tools/catalog.c")
target_link_libraries(clarus-catalog PRIVATE clarus-core)
add_custom_command(OUTPUT "${gen}/lang_catalog.c"
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/package.py"
        capture "${gen}/lang_catalog.c" "$<TARGET_FILE:clarus-catalog>"
    DEPENDS clarus-catalog package.py VERBATIM)

file(GLOB eci_sources CONFIGURE_DEPENDS "${root}/src/eci/*.c")
add_library(eci SHARED ${eci_sources} "${gen}/lang_catalog.c" "${root}/port/win32/eci.rc")
target_compile_definitions(eci PRIVATE ECI_BUILDING_LIBRARY)
target_link_libraries(eci PRIVATE clarus-core)

file(STRINGS "${root}/build.zig.zon" version_line REGEX "^[ 	]*[.]version[ 	]*=")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${root}/build.zig.zon")
if(NOT version_line MATCHES [=["([0-9]+[.][0-9]+[.][0-9]+)"]=])
    message(FATAL_ERROR "Missing Clarus version in build.zig.zon")
endif()
set(addon_version "${CMAKE_MATCH_1}")
configure_file(manifest.ini.in "${gen}/manifest.ini" @ONLY)
add_custom_target(nvda-addon ALL
    COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/package.py"
        package "${CMAKE_CURRENT_BINARY_DIR}/clarus-eci-${addon_version}.nvda-addon"
        "${gen}/manifest.ini" "$<TARGET_FILE:eci>" "$<TARGET_FILE:clarus-datac>" ${packs}
    DEPENDS eci clarus-datac package.py clarus.py VERBATIM)
