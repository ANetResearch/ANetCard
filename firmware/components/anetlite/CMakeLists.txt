# anetlite: an ANet light node (identity, hub registration, sealed messages,
# capability calls). The library opens no sockets; see README.md.
set(anetlite_srcs
    "src/access.cc"
    "src/cbor.cc"
    "src/cborpush.cc"
    "src/codec.cc"
    "src/crypto.cc"
    "src/deleg.cc"
    "src/hpke.cc"
    "src/identity.cc"
    "src/json.cc"
    "src/node.cc"
    "src/noise.cc"
    "src/node_rx.cc"
    "src/node_send.cc"
    "src/relay.cc"
    "src/seal_in.cc"
    "src/seal_out.cc"
    "third_party/monocypher/monocypher.c"
    "third_party/monocypher/monocypher-ed25519.c")
if(CONFIG_ANETLITE_IDF_GLUE)
    list(APPEND anetlite_srcs "idf/anetlite_idf.cc")
endif()

# Requirements are not conditional: sdkconfig is not known when the build
# system expands them.
idf_component_register(
    SRCS ${anetlite_srcs}
    INCLUDE_DIRS "include" "idf"
    PRIV_INCLUDE_DIRS "src" "third_party/monocypher"
    REQUIRES mbedtls
    PRIV_REQUIRES esp_http_client esp-tls nvs_flash esp_timer esp_hw_support)

if(CONFIG_ANETLITE_SHA256_PSA)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ANETLITE_SHA256_PSA=1)
endif()
if(CONFIG_ANETLITE_OPTIMIZE_SIZE)
    # The protocol code for size; the SHA-256 compression function (the
    # registration proof of work) and Monocypher for speed.
    target_compile_options(${COMPONENT_LIB} PRIVATE -Os)
    set_source_files_properties("src/crypto.cc" PROPERTIES COMPILE_OPTIONS "-O2")
    set_source_files_properties(
        "third_party/monocypher/monocypher.c" "third_party/monocypher/monocypher-ed25519.c"
        PROPERTIES COMPILE_OPTIONS "-O2;-Wno-unused-parameter")
else()
    set_source_files_properties(
        "third_party/monocypher/monocypher.c" "third_party/monocypher/monocypher-ed25519.c"
        PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter")
endif()
