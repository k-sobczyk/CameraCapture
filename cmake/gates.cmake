# Settings used only by the quality gates (see CMakePresets.json). Normal builds never load this file.
#
# The presets inject it right after project() through CMAKE_PROJECT_ccap_INCLUDE, so CMakeLists.txt does
# not need to know about the gates.

# CMakeLists.txt points every build at <repo>/build. Give each preset its own copy of the
# dependencies, so a sanitizer build never overwrites the objects of a normal one.
set(FETCHCONTENT_BASE_DIR "${CMAKE_BINARY_DIR}/_deps" CACHE PATH "FetchContent base dir" FORCE)

# Every warning is an error. The categories below are off, because the existing code already triggers them.
# New code does not get away with them: scripts/lint_changed.sh turns them back on for changed lines.
# Fixed a whole category? Delete its line.
set(CCAP_WARNINGS
    -Wall
    -Wextra
    -Werror
    -Wno-missing-field-initializers
    -Wno-parentheses
    -Wno-sign-compare
    -Wno-unused-but-set-variable
    -Wno-unused-function
    -Wno-unused-parameter
    -Wno-unused-variable
)
if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    list(APPEND CCAP_WARNINGS -Wno-unused-private-field)
endif ()

# Runs at the end of the root CMakeLists.txt, when all targets exist. Third-party targets live in
# other directories, so they are not affected.
function(ccap_apply_warnings)
    set(directories "${CMAKE_SOURCE_DIR}")
    if (CCAP_BUILD_TESTS)
        list(APPEND directories "${CMAKE_SOURCE_DIR}/tests")
    endif ()
    foreach (directory IN LISTS directories)
        get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach (target IN LISTS targets)
            get_target_property(type ${target} TYPE)
            if (type MATCHES "EXECUTABLE|LIBRARY" AND NOT type STREQUAL "INTERFACE_LIBRARY")
                target_compile_options(${target} PRIVATE ${CCAP_WARNINGS})
            endif ()
        endforeach ()
    endforeach ()
endfunction()

cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL ccap_apply_warnings)
