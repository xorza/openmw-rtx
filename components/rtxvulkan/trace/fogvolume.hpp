#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

#include <vulkan/vulkan_core.h>

#include <components/rtx/world/fognoise.hpp>
#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/device/memory/descriptorsets.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/frame/tracepast.hpp>

#include "tracetuple.hpp"

namespace Rtx
{
    class GpuTimer;
    class TraceKernels;

    class Device;

    /// The fog's fractal field, on the device, drawn once for the run: what the weather, the hour
    /// and the cell decide are numbers the shader already has. `Rtx::sFogNoise` says what is in it.
    class FogTile
    {
    public:
        /// Submits the upload of `noise` and waits for it. Not on the frame path.
        FogTile(const Device& device, FogField noise);

        /// Draws `noise` over the field, every level, and waits for it: for a test that states the
        /// field a trace reads. Nothing may be in flight.
        void describe(const Device& device, FogField noise);

        /// The shape a coverage band is cut out of, and a second field decorrelated from it.
        const Image& getField() const { return mField; }

        /// Linear, mipmapped and wrapping on all three axes: a tap that clamped would smear the last
        /// texel of one tile across the whole landscape.
        VkSampler getSampler() const { return mSampler.get(); }

    private:
        Image mField;
        Sampler mSampler;
    };

    /// The air in front of the eye, integrated once for a column of `FOG_VOLUME_SCALE` squared pixels rather than once
    /// per pixel, over a field that has no detail at a pixel's size. Two volumes, because a froxel's scattering and
    /// extinction are properties of the point and reproject exactly, while the integral along a ray from this eye
    /// reprojects into nothing: the point pair is filtered and the integral taken afterwards, every frame. The sun
    /// keeps a channel of its own with its phase divided out, because Mie scattering peaks within a degree of the sun's
    /// line and a column is a quarter of a degree across; the trace puts the phase back.
    class FogVolume
    {
    public:
        /// Lays every image out and empties it in one submit it waits for: `begin` does not discard the point pair, so
        /// the first frame reads a history nothing has written. `width` and `height` are the camera's, in pixels; the
        /// images are the frame's targets, as the chain's are. Where `past` drops what a trace leaves, the point pair
        /// is one image, which every trace both writes and names as its history and none reads as one.
        FogVolume(
            const Device& device, const SetLayout& layout, std::uint32_t width, std::uint32_t height, TracePast past);

        /// What a volume for a camera this size takes of the device's memory.
        static VkDeviceSize bytesAt(const Device& device, std::uint32_t width, std::uint32_t height, TracePast past);

        /// The set every fog volume is addressed through, made once and outliving all of them, for
        /// the reason `GBuffer::describeLayout` gives.
        static SetLayout describeLayout(const Device& device);

        /// How many columns across and down the grid is — not pixels.
        std::uint32_t getColumns() const { return mColumns; }
        std::uint32_t getRows() const { return mRows; }

        /// The columns and rows a trace of `pixels` fills and integrates: those its pixels cover, the one past them
        /// that the pixel at the far edge interpolates against, and the one past that which the integrate pass's tent
        /// reads, and never more than the grid. So a picture traces what it reads even though a larger picture grew the
        /// grid (the doll's preview left every map tile after it tracing three to seven times its own air).
        VkExtent2D tracedFor(VkExtent2D pixels) const;

        /// Turns to the other half of the point pair, for the trace about to be recorded: the half
        /// the last trace wrote becomes this one's history. Once a trace and never once a frame,
        /// because a frame the ring closes untraced wrote no air, and a turn for it left the next
        /// trace reading the air of the trace before last. Answers whether that half is the trace
        /// before's (`Shaders::AIR_HISTORY`): not at a volume's first trace, nor after one that rested.
        bool turn()
        {
            mNow = 1 - mNow;
            return std::exchange(mTraced, true) && mPast == TracePast::Kept;
        }

        /// A trace nothing reads the air of (`Shaders::AIR_SCATTERS`, `AIR_LIGHTS`): no pass runs into the
        /// volume, which rests as it is, and the trace after it has no history.
        void rest() { mTraced = false; }

        /// The set every pass binds for the trace being recorded: the point pair as it stood at the
        /// last trace, the same pair and the lamps to write this one, and the integrated pair.
        VkDescriptorSet getSet() const { return mSets.get(mNow); }

        /// What the air's passes of one trace are recorded with.
        struct Passes
        {
            const TraceKernels& mKernels;

            /// The tuple the frame runs (`TraceKernels::tupleFor`).
            TraceTuple mTuple;

            /// The frame's extent, in pixels, which says how much of the grid the trace fills (`tracedFor`).
            VkExtent2D mPixels{};

            /// Who reads the air this trace, `Shaders::AIR_*` (`VisibilityInputs::mAir`).
            std::uint32_t mAir = 0;

            /// Null where the run is not being timed.
            GpuTimer* mTimer = nullptr;
        };

        /// Records the air's three passes into this volume, with the barriers between them: where each column's
        /// ray stops, a launch; what fills the froxels short of it, a launch; and the columns integrated, a
        /// dispatch. **Nothing where nothing reads the air** (`Shaders::AIR_SCATTERS`, `AIR_LIGHTS`): a picture
        /// inside the interface and a cell of no fog with no instance seen through trace none, and the volume rests
        /// as it is (`rest`). Set 0 stands pushed against the launches' layout and the stages' (`TraceInputs::push`).
        void record(VkCommandBuffer commands, const Passes& passes) const;

    private:
        /// The point pair, and so the sets: one wired each way round. Two whatever the frames in
        /// flight, because each trace's head barrier orders it after the last one's writes.
        static constexpr std::uint32_t sParities = 2;

        /// Which of the pair the trace being recorded writes, the other being its history —
        /// `turn`.
        std::uint32_t mNow = 0;
        bool mTraced = false;

        std::uint32_t mColumns = 0;
        std::uint32_t mRows = 0;
        TracePast mPast;

        /// What the air scatters and takes out at a point: the sky, both moons and every lamp in
        /// `rgb`, the extinction per world unit in `a`. The pair a frame reprojects and averages.
        std::array<Image, sParities> mScatter;

        /// The sun's transport to that point with the phase divided out in `r`, what the lamp ray
        /// found in `g`, what the ambient's found in `b`: three answers of one ray each, filtered
        /// together because each is nought or one at an edge the grid cannot resolve; and in `a` the sun's
        /// source there, its transport by the air's density.
        std::array<Image, sParities> mSunward;

        /// What the ray to the lamp the eye's own draw held found, filtered as `mSunward`'s answers are: the lamp
        /// ray `mSunward` holds is a puff's, drawn by each lamp's light, and this one is drawn by that light turned
        /// toward the eye (`lampsInAir`).
        std::array<Image, sParities> mEyeSeeing;

        /// One half of a point pair for a parity: the first alone where the past is dropped.
        const Image& pointOf(const std::array<Image, sParities>& pair, std::size_t parity) const
        {
            return pair[mPast == TracePast::Kept ? parity : 0];
        }

        /// What every lamp reaching a froxel delivers into it, per steradian, integrated over the
        /// froxel's stretch. One image, because an integral carries no draw to average away and a
        /// filtered flicker would lag the lantern.
        Image mLamps;

        /// The same two quantities accumulated front to back, which is what a pixel reads. `a` of
        /// the first is what is left of a ray at that depth; the second is the sun's one channel.
        Image mAir;
        Image mAirSunward;

        /// What each slice holds once every filter is applied (`FogSlice`), which a pixel steps
        /// through from the last edge it passed to where its surface stands.
        Image mSlice;
        Image mSliceSunward;

        /// `mSunward`'s answers as the integrate pass takes them for the air, the sun's and the
        /// ambient's with the neighbours across the screen averaged in and the lamp's the froxel's own:
        /// what a puff of smoke is lit by (`puffLight`).
        /// Written by that pass and not over `mSunward`, which is the next trace's history.
        Image mSeeing;

        /// How far each column's ray runs this frame before it meets a surface, in world units: the
        /// jittered ray the froxels draw along in the first channel, the block's middle the lamps
        /// are integrated along in the second.
        Image mColumnDepth;

        /// What each moon puts into the air along each column's ray, one layer a moon.
        Image mColumnMoons;

        /// Linear and clamped on all three axes: a column at the edge of the screen has no
        /// neighbour, and the nearest and furthest slices are all a shorter or longer ray can be
        /// charged for.
        Sampler mSampler;

        DescriptorSets mSets;
    };
}
