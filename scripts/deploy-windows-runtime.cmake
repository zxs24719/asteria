cmake_minimum_required(VERSION 3.24)

if(NOT WIN32)
    message(FATAL_ERROR "The Asteria Windows runtime collector must run on Windows.")
endif()
if(NOT DEFINED APP_EXECUTABLE OR NOT EXISTS "${APP_EXECUTABLE}")
    message(FATAL_ERROR "APP_EXECUTABLE must name the deployed AsteriaXMPP.exe.")
endif()
if(NOT DEFINED DEPLOY_DIR OR NOT IS_DIRECTORY "${DEPLOY_DIR}")
    message(FATAL_ERROR "DEPLOY_DIR must name the Windows runtime directory.")
endif()

set(_runtime_directories "$ENV{ASTERIA_DEPLOY_RUNTIME_DIRS}")
set(_runtime_modules "$ENV{ASTERIA_DEPLOY_RUNTIME_MODULES}")
list(REMOVE_DUPLICATES _runtime_directories)
list(REMOVE_DUPLICATES _runtime_modules)

file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${APP_EXECUTABLE}"
    MODULES ${_runtime_modules}
    DIRECTORIES ${_runtime_directories}
    RESOLVED_DEPENDENCIES_VAR _resolved_dependencies
    UNRESOLVED_DEPENDENCIES_VAR _unresolved_dependencies
    CONFLICTING_DEPENDENCIES_PREFIX _conflicting_dependencies
    PRE_EXCLUDE_REGEXES
        "^[Vv][Cc][Rr][Uu][Nn][Tt][Ii][Mm][Ee].*"
        "^[Mm][Ss][Vv][Cc][Pp].*"
        "^[Cc][Oo][Nn][Cc][Rr][Tt].*"
        "^[Aa][Pp][Ii]-[Mm][Ss]-[Ww][Ii][Nn]-.*"
        "^[Ee][Xx][Tt]-[Mm][Ss]-[Ww][Ii][Nn]-.*"
    POST_EXCLUDE_REGEXES
        ".*/[Ww][Ii][Nn][Dd][Oo][Ww][Ss]/[Ss][Yy][Ss][Tt][Ee][Mm]32/.*"
        ".*/[Ww][Ii][Nn][Dd][Oo][Ww][Ss]/[Ss][Yy][Ss][Ww][Oo][Ww]64/.*"
)

if(_conflicting_dependencies_FILENAMES)
    set(_conflict_messages)
    foreach(_filename IN LISTS _conflicting_dependencies_FILENAMES)
        set(_conflict_paths_var "_conflicting_dependencies_${_filename}")
        list(JOIN ${_conflict_paths_var} ", " _conflict_paths)
        list(APPEND _conflict_messages "${_filename}: ${_conflict_paths}")
    endforeach()
    list(JOIN _conflict_messages "\n  " _conflict_text)
    message(FATAL_ERROR
        "Multiple different DLLs with the same filename were found. "
        "Narrow the dependency prefixes so each DLL name resolves uniquely:\n  "
        "${_conflict_text}")
endif()

set(_unexpected_unresolved)
foreach(_dependency IN LISTS _unresolved_dependencies)
    get_filename_component(_name "${_dependency}" NAME)
    if(NOT _name MATCHES "^[Aa][Pp][Ii]-[Mm][Ss]-[Ww][Ii][Nn]-" AND
       NOT _name MATCHES "^[Ee][Xx][Tt]-[Mm][Ss]-[Ww][Ii][Nn]-")
        list(APPEND _unexpected_unresolved "${_dependency}")
    endif()
endforeach()

if(_unexpected_unresolved)
    list(JOIN _unexpected_unresolved "\n  " _missing_text)
    message(FATAL_ERROR
        "Could not resolve all non-system runtime DLLs. Add the directories "
        "containing these dependencies to -DependencyPrefixes, then rebuild:\n  "
        "${_missing_text}")
endif()

list(REMOVE_DUPLICATES _resolved_dependencies)
set(_copied_count 0)
foreach(_dependency IN LISTS _resolved_dependencies)
    file(TO_CMAKE_PATH "${_dependency}" _normalised_dependency)
    if(_normalised_dependency MATCHES
       "/[Ww][Ii][Nn][Dd][Oo][Ww][Ss]/([Ss][Yy][Ss][Tt][Ee][Mm]32|[Ss][Yy][Ss][Ww][Oo][Ww]64)/")
        continue()
    endif()

    get_filename_component(_name "${_dependency}" NAME)
    set(_destination "${DEPLOY_DIR}/${_name}")
    if(EXISTS "${_destination}")
        file(SHA256 "${_dependency}" _source_hash)
        file(SHA256 "${_destination}" _destination_hash)
        if(NOT _source_hash STREQUAL _destination_hash)
            message(FATAL_ERROR
                "Runtime DLL name collision: '${_dependency}' and "
                "'${_destination}' contain different files. Refusing to "
                "overwrite one dependency with another.")
        endif()
    else()
        file(COPY_FILE "${_dependency}" "${_destination}" ONLY_IF_DIFFERENT)
        math(EXPR _copied_count "${_copied_count} + 1")
    endif()
endforeach()

list(LENGTH _resolved_dependencies _resolved_count)
message(STATUS "Resolved ${_resolved_count} runtime dependencies; copied ${_copied_count} additional DLL files.")
