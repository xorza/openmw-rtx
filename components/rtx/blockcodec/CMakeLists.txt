# rgbcx, Rich Geldreich's BC1 and BC3 encoder and BC1, BC4 and BC5 decoder, bc7enc, his BC7 encoder, and bc7decomp, his
# BC7 decoder: bc7enc_rdo at b9438627eef73a1157e84201b6fa6eb2ffd6d9f0, cut down to what the tree calls and made to make
# the same blocks sooner (`RtxChainBuildTest`, docs/research/2026-11-13-preparation-cpu-by-codec.md) with the vector
# instructions the tree's x86-64-v2 has:
# - bc1encode.cpp searches at one level, ten, for a sampler that rounds as the specification does, and never makes black of a
#   hole. Its two selector searches walk a block four texels at a time, and a search over total orderings orders the
#   texels by counting, fits and rounds every ordering's endpoints a channel a lane before any is searched, and searches
#   each pair of them once;
# - bc7encode.cpp is asked for the modes a block may take and whether its error is weighed in luma and chroma. A cell's
#   selectors are found sixteen pixels at once; its sums, its projection and its RGB least squares a lane a sum; mode 5's
#   alphas sixteen at once; a partition's estimate both its subsets and all sixteen pixels at once, with no pixel
#   gathered; and a block's fields are written into two 64-bit halves;
# - bc7decode.cpp reads every mode, by SSE2 alone.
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
        bc7.hpp
        bc7decode.hpp
        blockalpha.hpp
        blocktexels.hpp
        colourblock.hpp
)
# Moved as they were: held to the tree's warnings once they are written in its style.
target_compile_options(openmw-rtx-blockcodec PRIVATE $<IF:$<CXX_COMPILER_FRONTEND_VARIANT:MSVC>,/w,-w>)
