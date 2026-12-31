include("${PROJECT_SOURCE_DIR}/cmake/Benchmarks.cmake")

openmw_add_benchmark(openmw_rtx_chain_encode_benchmark SOURCES chainencode.cpp LINKS openmw-rtx-preprocess-texture)
