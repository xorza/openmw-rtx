#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#include <optional>
#include <stop_token>
#include <string_view>
#include <thread>
#include <vector>

#include <components/rtx/common/jobprogress.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/threads/job.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>
#include <components/rtxvulkan/pipeline/shadercode.hpp>
#include <components/rtxvulkan/pipeline/tracepipeline.hpp>
#include <components/rtxvulkan/shaders/shared/bindings.h>
#include <components/rtxvulkan/shaders/shared/traceconstants.h>

#include "stage.hpp"
#include "tracelayouts.hpp"
#include "tracetuple.hpp"

namespace Rtx::Testing
{
    class RendererProbe;
}

namespace Rtx
{
    class Device;
    struct TraceSubject;

    /// A launch of the trace beside its stages: a ray generation stage.
    enum class Launch : std::uint8_t
    {
        /// What zeroes every falling sprite under a roof.
        SpriteShelter,

        /// What each emitter is for this camera.
        SpriteEmitters,
    };

    /// A kernel the trace made, and which of its kernels it is.
    struct NamedKernel
    {
        std::string_view mName;
        const Pipeline* mPipeline = nullptr;

        /// Which tuple it runs, `TraceTuple::index`: the whole one for a kernel no tuple changes.
        std::uint32_t mTuple = 0;
    };

    /// What the kernels are made by, fixed for their life: what counts is which binary was built and not what is
    /// being looked at.
    struct KernelOptions
    {
        /// Whether the frame counts for the host, the hits and the values that were not finite: a harness
        /// facility, specialized away rather than branched on.
        bool mCounting = false;

        /// Whether a kernel is made a tuple behind the full tuple's, or the full tuple's alone answers every
        /// frame (`RenderProfile::mSpecializeKernels`).
        bool mSpecialize = true;

        /// Whether the kernels write the masks the upscaler reads.
        UpscaleMasks mMasks = UpscaleMasks::Written;
    };

    /// Every kernel of the trace, compiled on threads of its own, because the frame path must not be able to
    /// compile: the trace took 2.8 seconds on a cold cache, and a frame that stopped for one was `Xid 109, CTX
    /// SWITCH TIMEOUT` and a device reset.
    ///
    /// **The full tuple first, on every hand**, which every frame draws with until its own is made: its constants
    /// are all true and the shaders' own tests answer the rest. **Every other tuple behind it, on half the hands**,
    /// since the game runs meanwhile, a kernel a turn, the tuple a frame waits on first (Dolphin's and Godot's way
    /// with the shader a frame stands on).
    ///
    /// **One pipeline for the tuples a stage reads alike**: a constant its module does not read compiles to the
    /// same kernel either way, so each stage's tuples are mapped to the tuple that stands for them before a hand
    /// starts, from the modules alone, and a hand makes each such kernel once.
    class TraceKernels
    {
    public:
        /// Starts the compile and returns without it: `tupleFor` and `await` wait for it.
        ///
        /// @param layouts what every kernel is made against, which outlive this (`TraceInputs`).
        TraceKernels(const Device& device, const TraceLayouts& layouts, const KernelOptions& options);

        TraceKernels(const TraceKernels&) = delete;
        TraceKernels& operator=(const TraceKernels&) = delete;
        ~TraceKernels() = default;

        /// The tuple a frame of `subject` runs: its own where that is made, and the full one until then, which the
        /// compile then takes first. **Waits for the kernels a frame draws with, and throws what making one
        /// threw**: the one wait of a trace, asked once ahead of its first launch, so every accessor below reads a
        /// kernel that stands. Resolved from this frame's subject and nothing kept between frames: a doorway moves
        /// the tuple, and a dusk moves none.
        TraceTuple tupleFor(const TraceSubject& subject) const;

        /// Waits `patience` at most for `set`'s kernels, and says how many are made, every tuple's counted as one;
        /// throws what making one threw. For a host drawing a loading screen while it waits.
        JobProgress await(KernelSet set, std::chrono::milliseconds patience) const;

        /// `stage`'s kernel of `tuple`, which `tupleFor` answered.
        const ComputePipeline<Shaders::StageConstants>& stage(Stage stage, TraceTuple tuple) const;

        /// `stage`'s kernel for the tiles of class `kind` in a frame of `frame`: the class's own where its tuple is
        /// made, and the frame's until then, which computes what a lesser class's would.
        const ComputePipeline<Shaders::StageConstants>& stage(Stage stage, TraceTuple frame, StageClass kind) const;

        /// The dispatch that integrates the froxels' columns, which no tuple changes: every question was answered
        /// by the dispatch that filled them. Made against the stages' layout, so it reads the set they are pushed.
        const ComputePipeline<Shaders::StageConstants>& fogIntegrate() const;

        /// The dispatch that finds where each column of froxels ends, which no tuple changes.
        const ComputePipeline<Shaders::StageConstants>& fogDepth() const;

        /// The dispatch that fills the froxels in a frame of `tuple`, which `tupleFor` answered: a kernel the sea.
        const ComputePipeline<Shaders::StageConstants>& fogScatter(TraceTuple tuple) const;

        /// `launch`'s kernel, which no tuple changes.
        const TracePipeline<NoConstants>& launch(Launch launch) const;

        /// The launch that composites the puffs over the shown frame, which no tuple changes.
        const TracePipeline<Shaders::PuffConstants>& spriteComposite() const;

        /// Every kernel made, once the whole compile is over, which this waits for: for what is asked of a kernel
        /// and not of a frame, which is what its compiler made of it (`PipelineReport::compiledUseOf`). A stage's
        /// under each tuple that runs it, and a kernel no tuple changes once, under the whole one.
        void list(std::vector<NamedKernel>& out) const;

    private:
        using StagePipeline = std::unique_ptr<ComputePipeline<Shaders::StageConstants>>;
        using LaunchPipeline = std::unique_ptr<TracePipeline<NoConstants>>;

        /// A kernel a hand makes: a stage's of a tuple, the froxels' of a sea, or one no tuple changes.
        struct Slot;

        /// The kernels a frame draws with and, behind them, every other tuple's: the job's two phases.
        void compileDrawing(const std::stop_token& stop, Job& job);
        void compileTuples(const std::stop_token& stop, Job& job);

        /// Makes the kernel `slot` names into its place in the tables below. On a hand, each slot one hand's.
        void make(const Slot& slot);

        bool isMade(TraceTuple tuple) const;

        const Device& mDevice;
        TraceLayouts mLayouts;
        KernelOptions mOptions;

        /// The thread that asked for the kernels, which a hand's validation errors are filed under.
        std::thread::id mCaller = std::this_thread::get_id();

        /// Every module the kernels run, read once with its interface by the compile before its hands start, and
        /// shared by them: on the compile's thread, so a file that cannot be read is thrown to every wait as a
        /// kernel that cannot be made is. Let go by the compile once its hands are joined.
        std::optional<ShaderCode> mCode;

        /// Which tuple's kernel a stage of a tuple runs, by `TraceTuple::index`: the tuple with every constant
        /// the stage's module reads none of at the full tuple's value. Filled from the modules before a hand
        /// starts, and constant from there.
        std::array<std::array<std::uint8_t, TraceTuple::sCount>, sStages.size()> mCanonical{};

        /// A stage's kernels, at the tuples that stand for others (`mCanonical`); the other places stay empty.
        std::array<std::array<StagePipeline, TraceTuple::sCount>, sStages.size()> mStages;

        /// The froxels' kernel without a sea and with one, the only constant its module reads.
        std::array<StagePipeline, 2> mScatter;

        StagePipeline mDepth;
        LaunchPipeline mSpriteShelter;
        LaunchPipeline mSpriteEmitters;
        std::unique_ptr<TracePipeline<Shaders::PuffConstants>> mSpriteComposite;
        StagePipeline mIntegrate;

        /// Says a tuple unmade again, for the frame a player's first are: drawn through the whole tuple while its
        /// own is still being made.
        friend class Testing::RendererProbe;

        /// Which tuples are made whole, each set by the hand that landed its last kernel and read by the frame
        /// that picks its tuple before it reads one of them: the edge every accessor stands behind.
        std::array<std::atomic<bool>, TraceTuple::sCount> mMade{};

        /// The tuple a frame last wanted and found unmade (`tupleFor`), whose kernels the hands take first.
        /// `TraceTuple::sCount` for none.
        mutable std::atomic<std::uint32_t> mWanted{ TraceTuple::sCount };

        /// Set once the kernels a frame draws with stand, or failed as the making of one did.
        std::promise<void> mDrawnPromise;
        std::shared_future<void> mDrawn;

        /// The compile, counted a kernel at a time through the drawing set and a tuple at a time behind it. Last,
        /// so it is stopped and joined before the tables it fills go.
        Job mCompiling;
    };
}
