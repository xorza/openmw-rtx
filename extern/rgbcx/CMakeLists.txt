# rgbcx, Rich Geldreich's BC1 and BC3 encoder and BC1, BC4 and BC5 decoder, bc7enc, his BC7 encoder, and bc7decomp, his
# BC7 decoder: bc7enc_rdo at b9438627eef73a1157e84201b6fa6eb2ffd6d9f0, cut down to what the tree calls and made to make
# the same blocks sooner (`RtxChainBuildTest`, docs/research/2026-11-13-preparation-cpu-by-codec.md) with the vector
# instructions the tree's x86-64-v2 has:
# - rgbcx.cpp searches at one level, ten, for a sampler that rounds as the specification does, and never makes black of a
#   hole. Its two selector searches walk a block four texels at a time, and a search over total orderings orders the
#   texels by counting, fits and rounds every ordering's endpoints a channel a lane before any is searched, and searches
#   each pair of them once;
# - bc7enc.cpp is asked for the modes a block may take and whether its error is weighed in luma and chroma. A cell's
#   selectors are found sixteen pixels at once; its sums, its projection and its RGB least squares a lane a sum; mode 5's
#   alphas sixteen at once; a partition's estimate both its subsets and all sixteen pixels at once, with no pixel
#   gathered; and a block's fields are written into two 64-bit halves;
# - bc7decomp.cpp reads every mode, by SSE2 alone.
# MIT or public domain, at the end of each; the MIT texts ship as files/licenses/rgbcx.txt and, for bc7enc's later
# copyright year, files/licenses/bc7enc.txt.
add_library(rgbcx STATIC)
target_sources(
    rgbcx
    PRIVATE
        rgbcx.cpp
        bc7enc.cpp
        bc7decomp.cpp
        include/rgbcx/rgbcx.h
        include/rgbcx/bc7enc.h
        include/rgbcx/bc7decomp.h
)
target_include_directories(rgbcx SYSTEM PUBLIC include)
target_include_directories(rgbcx PRIVATE .)
