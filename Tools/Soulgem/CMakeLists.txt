# Soulgem (working title): offline asset pipeline that "cooks" Blender scenes into engine-ready binaries.
#
#   Assets/*.blend ──(Blender headless + cook/soulgem_cook.py)──▶ build/<preset>/assets/*.sgm
#                                                               └─▶ copied next to Client.exe
#
#   Soulgem          runtime reader library (validating, zero-copy), linked by Client
#   soulgem-inspect  CLI: validate + dump a .sgm, checks triangle winding (--strict for CI)
#   soulgem_cook()   CMake function that adds a cook step per .blend

add_library(Soulgem STATIC
    include/Soulgem/SgmFormat.h
    include/Soulgem/SgmReader.h
    src/SgmReader.cpp)
add_library(Project::Soulgem ALIAS Soulgem)
target_include_directories(Soulgem PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(Soulgem PUBLIC project_options)
set_target_properties(Soulgem PROPERTIES FOLDER "Tools/Soulgem")

add_executable(soulgem-inspect inspect/main.cpp)
target_link_libraries(soulgem-inspect PRIVATE Project::Soulgem)
set_target_properties(soulgem-inspect PROPERTIES FOLDER "Tools/Soulgem")

# ---------------------------------------------------------------------------
# Blender discovery: newest "Blender x.y" install wins; override with -DSOULGEM_BLENDER=<path>.
# ---------------------------------------------------------------------------
file(GLOB _soulgem_blender_dirs LIST_DIRECTORIES true "$ENV{ProgramFiles}/Blender Foundation/Blender *")
list(SORT _soulgem_blender_dirs COMPARE NATURAL ORDER DESCENDING)
find_program(SOULGEM_BLENDER NAMES blender HINTS ${_soulgem_blender_dirs}
    DOC "Blender executable used by Soulgem to cook .blend assets")
if(SOULGEM_BLENDER)
    message(STATUS "Soulgem: cooking with ${SOULGEM_BLENDER}")
else()
    message(WARNING "Soulgem: Blender not found; .blend assets will not be cooked (set SOULGEM_BLENDER). "
                    "The client falls back to primitive meshes.")
endif()

set(SOULGEM_COOK_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/cook/soulgem_cook.py CACHE INTERNAL "")
set(SOULGEM_ASSET_DIR ${CMAKE_BINARY_DIR}/assets CACHE INTERNAL "Cooked asset output directory")
file(MAKE_DIRECTORY ${SOULGEM_ASSET_DIR})

# soulgem_cook(<out_list_var> SOURCE <file.blend> NAME <name> [OPTIONS <cook args>...])
# Adds a build rule ${SOULGEM_ASSET_DIR}/<name>.sgm, re-cooked when the .blend or the cook script changes,
# and appends the output path to <out_list_var> (feed it to add_custom_target(... DEPENDS ...)).
function(soulgem_cook OUT_VAR)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "SOURCE;NAME" "OPTIONS")
    if(NOT ARG_SOURCE OR NOT ARG_NAME)
        message(FATAL_ERROR "soulgem_cook: SOURCE and NAME are required")
    endif()
    if(NOT SOULGEM_BLENDER)
        return()
    endif()

    set(output ${SOULGEM_ASSET_DIR}/${ARG_NAME}.sgm)
    add_custom_command(
        OUTPUT ${output}
        COMMAND ${SOULGEM_BLENDER} -b --factory-startup --python-exit-code 1 ${ARG_SOURCE}
                --python ${SOULGEM_COOK_SCRIPT} -- --out ${output} ${ARG_OPTIONS}
        DEPENDS ${ARG_SOURCE} ${SOULGEM_COOK_SCRIPT}
        COMMENT "Soulgem: cooking ${ARG_NAME}.sgm"
        VERBATIM)
    set(${OUT_VAR} ${${OUT_VAR}} ${output} PARENT_SCOPE)
endfunction()

if(PROJECT_BUILD_TESTS)
    add_executable(SoulgemTests tests/SoulgemTests.cpp)
    target_link_libraries(SoulgemTests PRIVATE Project::Soulgem TestHarness)
    set_target_properties(SoulgemTests PROPERTIES FOLDER "Tests")
    add_test(NAME SoulgemTests COMMAND SoulgemTests)
endif()
