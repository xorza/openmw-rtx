#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_STAGERECORD_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_STAGERECORD_GLSL

// What the trace hands its later stages of a pixel (`STAGE_RECORD`), with no image bound: the stages
// read and write it through `stage.glsl`, and the passes that write a pixel of the frame read its masks'
// halves (`upscalemasks.glsl`).

/// Which solid a pixel's stages light, as the trace found it: none, the eye's own behind its layers,
/// or what the pixel's field's water path found (`WaterRun`), cast again from the water the eye's ray
/// met.
const uint STAGE_NO_SOLID = 0u;
const uint STAGE_EYE_SOLID = 1u;
const uint STAGE_WATER_PATH = 2u;
/// A pixel whose eye met the sea, which the trace leaves to the water's stage (`WATER_STAGE`): its record
/// then holds the peel's eye in the bit after the kind, its layer and its turns in the bits after that, and
/// its start and the two shares its layers let through as their bits (`tracePixel`), in place of the
/// record's own fields.
const uint STAGE_WATER_PENDING = 3u;

/// Where a stage record's flags word holds whether a column of water on the pixel's path is one the
/// media stage marches (`WaterRun::mMarches`).
const uint STAGE_MEDIA = 1u << 3u;

/// And whether a see-through layer stands in front of the pixel's surface, whose peel the layers'
/// stage walks again: a pixel of a tile its list holds that no layer stands in is left as it is.
const uint STAGE_LAYERED = 1u << 4u;

/// And whether the solid is resolved at the detail of a picture (`SceneQuery::mDetailed`): the eye's
/// own, and a water path's that draws.
const uint STAGE_DETAILED = 1u << 5u;

/// And, once the bounce's stage has run (`bounce.comp`), whether the lobe drew the bounce: what it
/// brings back is the lobe's, and its landing is resolved at a picture's detail and shaded as seen
/// (`BounceDraw::mSpecular`).
const uint STAGE_BOUNCE_LOBE = 1u << 6u;

/// And whether a water path's solid is the mirror's (`WaterRun::mMirror`), whose normal the eye's surface channel
/// holds turned through the water's plane, as the filter sees the reflection.
const uint STAGE_MIRROR = 1u << 7u;

/// Where a stage record's flags word holds the class of the layers in front of the pixel's surface
/// (`StageRecord::mLayerClass`), two bits.
const uint STAGE_LAYER_CLASS_SHIFT = 8u;

/// And, past the class, whether the eye's solid wears the layer in front of it as its paint (`liesOn`), which the
/// paint stage meets again and resolves (`paint.comp`): every stage after it that
/// resolves the solid lays the paint over it (`storedSolidOf`), and the layers' stage stops at it.
const uint STAGE_DECAL_LIES = 1u << 10u;

/// What the trace hands its later stages of a pixel, `STAGE_RECORD`: which solid, through which eye and
/// from where along the eye's last ray, which the media stage casts again (`eyeAsk`, `WaterRun`); whether
/// the media stage marches a column of its path, whether a layer stands in front, and the detail the solid
/// is resolved at (`storedSolidOf`), whether a water path's is the mirror's, whether the solid wears a decal, and the
/// class of the layers in front (`STAGE_CLASS_*`), which the layers' list the tile joins says; and the two halves of the pane mask the whole pixel's light divides —
/// the layers' own light and how far apart they move from the surface — beside the water's share, which the
/// trace measured whole; and what the bounce's stage adds for its landing's.
struct StageRecord
{
    uint mKind;
    bool mArms;
    bool mMedia;
    bool mLayered;
    bool mDetailed;
    bool mBounceLobe;
    bool mMirror;
    bool mDecal;
    uint mLayerClass;
    float mTmin;
    float mPaneOwn;
    float mPaneApart;
    float mWaterMisMoved;
};

/// Four words: the kind, the eye and the flags in the first, the start's bits in the second, the
/// layers' light's in the third, and the two shares as halves in the fourth — the upscaler's masks
/// hold them in bytes.
uvec4 packStageRecord(StageRecord record)
{
    return uvec4(record.mKind | uint(record.mArms) << 2u | (record.mMedia ? STAGE_MEDIA : 0u)
            | (record.mLayered ? STAGE_LAYERED : 0u) | (record.mDetailed ? STAGE_DETAILED : 0u)
            | (record.mBounceLobe ? STAGE_BOUNCE_LOBE : 0u) | (record.mMirror ? STAGE_MIRROR : 0u)
            | (record.mDecal ? STAGE_DECAL_LIES : 0u) | record.mLayerClass << STAGE_LAYER_CLASS_SHIFT,
        floatBitsToUint(record.mTmin), floatBitsToUint(record.mPaneOwn),
        packHalf2x16(vec2(record.mPaneApart, record.mWaterMisMoved)));
}

StageRecord unpackStageRecord(uvec4 words)
{
    const vec2 shares = unpackHalf2x16(words.w);
    return StageRecord(words.x & 3u, ((words.x >> 2u) & 1u) != 0u, (words.x & STAGE_MEDIA) != 0u,
        (words.x & STAGE_LAYERED) != 0u, (words.x & STAGE_DETAILED) != 0u, (words.x & STAGE_BOUNCE_LOBE) != 0u,
        (words.x & STAGE_MIRROR) != 0u, (words.x & STAGE_DECAL_LIES) != 0u, (words.x >> STAGE_LAYER_CLASS_SHIFT) & 3u,
        uintBitsToFloat(words.y), uintBitsToFloat(words.z), shares.x, shares.y);
}

/// What the trace hands the water's stage for a pixel whose eye met the sea (`STAGE_WATER_PENDING`): which
/// eye, the layer the peel stood at, the turns it took, where its ray started, and what the panes and the
/// arms let through, and the class of the layers it peeled (`StageRecord::mLayerClass`). The first word as
/// `packStageRecord` lays its kind and eye, the layer in its next thirteen bits, the turns in the twelve above
/// them, `WALK_TURNS` at most, and the class in the two above those; the floats as their bits.
struct WaterPending
{
    bool mArms;
    uint mLayer;
    uint mTurns;
    uint mLayerClass;
    float mTmin;
    float mPanesThrough;
    float mArmsThrough;
};

uvec4 packWaterPending(WaterPending pending)
{
    return uvec4(STAGE_WATER_PENDING | uint(pending.mArms) << 2u | pending.mLayer << 3u | pending.mTurns << 16u
            | pending.mLayerClass << 28u,
        floatBitsToUint(pending.mTmin), floatBitsToUint(pending.mPanesThrough), floatBitsToUint(pending.mArmsThrough));
}

WaterPending unpackWaterPending(uvec4 words)
{
    return WaterPending(((words.x >> 2u) & 1u) != 0u, (words.x >> 3u) & 0x1fffu, (words.x >> 16u) & 0xfffu,
        (words.x >> 28u) & 3u, uintBitsToFloat(words.y),
        uintBitsToFloat(words.z), uintBitsToFloat(words.w));
}

#endif
