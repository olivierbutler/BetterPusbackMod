# Private compatibility modules used by the product and differential tests.
if(NOT TARGET BPB::Dependencies)
    message(FATAL_ERROR "Include deps/BPBDependencies.cmake before adding support")
endif()

add_library(bpb_support STATIC
    aircraft_file.c avl.c base64.c config.c dataref.c dataref_registry.c
    fs.c geom.c icao_locale.c list.c log.c math_support.c rng.c
    strings.c translate.c
    audio.c riff.c minimp3.c mp3_pcm.c widget.c glew.c)
if(APPLE)
    target_compile_definitions(bpb_support PRIVATE APL=1 LIN=0 IBM=0)
elseif(WIN32)
    target_compile_definitions(bpb_support PRIVATE APL=0 LIN=0 IBM=1
        UNICODE _UNICODE __USE_MINGW_ANSI_STDIO=1 _WIN32_WINNT=0x0602)
else()
    target_compile_definitions(bpb_support PRIVATE APL=0 LIN=1 IBM=0)
endif()
target_compile_definitions(bpb_support PRIVATE
    DEBUG _FILE_OFFSET_BITS=64 _GNU_SOURCE AL_ALEXT_PROTOTYPES
    XPLM200=1 XPLM210=1 XPLM300=1 XPLM301=1 XPLM303=1
    XPLM400=1 XPLM411=1 XPLM420=1)
target_compile_features(bpb_support PRIVATE c_std_11)
set_target_properties(bpb_support PROPERTIES POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden)
# The retained fixed-point decoder uses two's-complement wrap arithmetic.
set_source_files_properties(minimp3.c PROPERTIES COMPILE_OPTIONS "-fwrapv")
target_link_libraries(bpb_support PRIVATE BPB::Dependencies)
