cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED QML_FILE OR NOT EXISTS "${QML_FILE}")
    message(FATAL_ERROR "QML_FILE must name an existing QML file")
endif()

# Main.qml currently defines one root QML component and no nested Component
# declarations, so all object IDs in this file share the same ID scope.
file(STRINGS "${QML_FILE}" qml_lines)
set(seen_ids)
set(line_number 0)

foreach(line IN LISTS qml_lines)
    math(EXPR line_number "${line_number} + 1")
    if(line MATCHES "^[ \t]*id[ \t]*:[ \t]*([A-Za-z_][A-Za-z0-9_]*)")
        set(object_id "${CMAKE_MATCH_1}")
        list(FIND seen_ids "${object_id}" duplicate_index)
        if(NOT duplicate_index EQUAL -1)
            message(FATAL_ERROR
                "Duplicate QML id '${object_id}' in ${QML_FILE} near line ${line_number}")
        endif()
        list(APPEND seen_ids "${object_id}")
    endif()
endforeach()

list(LENGTH seen_ids id_count)
message(STATUS "Checked ${id_count} QML object IDs in ${QML_FILE}; all are unique")
