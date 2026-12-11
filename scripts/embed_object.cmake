# =====================================================================
#   Embeds a binary file into an object of the target, in a section of its own
#
#   cmake -DINPUT=<file> -DOUTPUT=<object> -DSECTION=<name> -DCOMPILER=<compiler of the target> "-DFLAGS=<its flags for assembly>"
#         -P embed_object.cmake
#
#   The object is assembled by the compiler of the target with the flags of the target (.incbin of the file into a read-only allocated
#   section), so that it has the attributes of the ABI of the code it is linked with: an object that objcopy makes from a binary has
#   the defaults of the format (on the RISC-V the soft-float ABI, which the linker refuses to link with the single-float code).
#   A missing or empty INPUT gives an empty section (the firmware without modules).
# =====================================================================
foreach(var INPUT OUTPUT SECTION COMPILER)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "embed_object.cmake: ${var} is required")
    endif()
endforeach()

set(_source "${OUTPUT}.S")
set(_text "    .section ${SECTION}, \"a\"\n")
if(EXISTS "${INPUT}")
    file(SIZE "${INPUT}" _size)
    if(_size GREATER 0)
        get_filename_component(_input "${INPUT}" ABSOLUTE)
        string(APPEND _text "    .incbin \"${_input}\"\n")
    endif()
endif()
file(WRITE "${_source}" "${_text}")

separate_arguments(_flags UNIX_COMMAND "${FLAGS}")
execute_process(
    COMMAND "${COMPILER}" ${_flags} -c -x assembler-with-cpp "${_source}" -o "${OUTPUT}"
    RESULT_VARIABLE _result
    ERROR_VARIABLE _error)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "embed_object.cmake: cannot assemble ${_source}: ${_error}")
endif()
