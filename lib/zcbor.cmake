find_program(ZCBOR_EXECUTABLE NAMES zcbor REQUIRED)
execute_process(
    COMMAND "${ZCBOR_EXECUTABLE}" --version
    OUTPUT_VARIABLE zcbor_version
    OUTPUT_STRIP_TRAILING_WHITESPACE
    COMMAND_ERROR_IS_FATAL ANY
)
if(NOT zcbor_version STREQUAL "zcbor 0.9.3")
    message(FATAL_ERROR "HOP requires zcbor 0.9.3, found '${zcbor_version}' at ${ZCBOR_EXECUTABLE}")
endif()

set(schema "${PROJECT_SOURCE_DIR}/docs/protocol/messages.cddl")
set(type_generator "${PROJECT_SOURCE_DIR}/scripts/generate_protocol.py")
set(out "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(public_headers "${out}/include")
set(message_header "${public_headers}/hop/provisioning/message_type.hpp")
set(codec_sources
    ${out}/hop_encode.c ${out}/hop_decode.c
    ${out}/zcbor_common.c ${out}/zcbor_encode.c ${out}/zcbor_decode.c ${out}/zcbor_print.c
)

# The host generator supplies both the codec and its matching C runtime.
add_custom_command(
    OUTPUT ${codec_sources} ${message_header}
           ${out}/hop_encode.h ${out}/hop_decode.h ${out}/hop_types.h
           ${out}/zcbor_common.h ${out}/zcbor_encode.h ${out}/zcbor_decode.h
           ${out}/zcbor_print.h ${out}/zcbor_tags.h
    COMMAND ${CMAKE_COMMAND} -E make_directory ${public_headers}/hop/provisioning
    COMMAND Python3::Interpreter ${type_generator} ${schema} ${message_header}
    COMMAND "${ZCBOR_EXECUTABLE}" code -c ${schema}
            -t message accepted -e -d -b 64 --copy-sources
            --output-c ${out}/hop.c --output-h ${out}/hop.h
    DEPENDS ${schema} ${type_generator} "${ZCBOR_EXECUTABLE}"
            ${PROJECT_SOURCE_DIR}/scripts/message_type.hpp.in
    VERBATIM
)

# Compile the generated sources with the target C compiler.
add_library(hop_cbor STATIC ${codec_sources})
target_include_directories(hop_cbor PUBLIC ${out})
target_compile_definitions(hop_cbor PUBLIC ZCBOR_CANONICAL)
target_compile_features(hop_cbor PRIVATE c_std_11)
