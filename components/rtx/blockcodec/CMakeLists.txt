# bc7enc, Rich Geldreich's BC7 encoder: bc7enc_rdo at
# b9438627eef73a1157e84201b6fa6eb2ffd6d9f0, cut down to what the tree calls and made to make the same blocks sooner
# (`RtxChainBuildTest`, docs/research/2026-11-13-preparation-cpu-by-codec.md) with the vector instructions the tree's
# x86-64-v2 has:
# - bc7encode.cpp is asked for the modes a block may take and whether its error is weighed in luma and chroma. A cell's
#   selectors are found sixteen pixels at once; its sums, its projection and its RGB least squares a lane a sum; mode 5's
#   alphas sixteen at once; a partition's estimate both its subsets and all sixteen pixels at once, with no pixel
#   gathered; and a block's fields are written into two 64-bit halves.
# MIT or public domain, at the end of each; the MIT texts ship as files/licenses/rgbcx.txt and, for bc7enc's later
# copyright year, files/licenses/bc7enc.txt.
openmw_add_library(
    openmw-rtx-blockcodec
    LINKS
        OpenSceneGraph::headers
    SOURCES
        bc1decode.cpp
        bc1encode.cpp
        bc7decode.cpp
        bc7encode.cpp
        blockalpha.cpp
        colourblock.cpp
    HEADERS
        bc1.hpp
        bc1orderings.hpp
        bc1tables.hpp
        bc7.hpp
        bc7format.hpp
        blockalpha.hpp
        blocktexels.hpp
        colourblock.hpp
        vectors.hpp
)
# Moved as it was: held to the tree's warnings once it is written in its style.
set_source_files_properties(
    bc1encode.cpp
    bc7encode.cpp
    PROPERTIES
        COMPILE_OPTIONS
            $<IF:$<CXX_COMPILER_FRONTEND_VARIANT:MSVC>,/w,-w>
)
