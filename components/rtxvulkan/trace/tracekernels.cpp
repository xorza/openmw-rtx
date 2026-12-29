#include "tracekernels.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <exception>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>

#include <components/crashcatcher/crash.hpp>
#include <components/rtx/threads/parallel.hpp>
#include <components/rtxvulkan/device/bringup/validation.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/spirv/spirvinterface.hpp>

#include "tracesubject.hpp"

namespace Rtx
{
    namespace
    {
        /// What a hand makes: a stage's kernel of a tuple, the froxels' of a sea, or one no tuple changes.
        enum class KernelKind : std::uint8_t
        {
            Stage,
            Scatter,
            Depth,
            Shelter,
            Emitters,
            Composite,
            Integrate,
        };

        /// The module that fills the froxels.
        constexpr std::string_view sScatterModule = "fogscatter.comp.spv";

        /// A kernel no tuple changes: the module it runs and the name it is listed under.
        struct SingleRow
        {
            KernelKind mKind;
            std::string_view mModule;
            std::string_view mName;
        };

        /// The kernels no tuple changes, the air's depth and integrate and the sprites' three launches, in the order
        /// `list` names them.
        constexpr std::array<SingleRow, 5> sSingles{
            SingleRow{ KernelKind::Depth, "fogdepth.comp.spv", "fog depth" },
            SingleRow{ KernelKind::Composite, "spritecomposite.rgen.spv", "sprite composite" },
            SingleRow{ KernelKind::Shelter, "spriteshelter.rgen.spv", "sprite shelter" },
            SingleRow{ KernelKind::Emitters, "spriteemitters.rgen.spv", "sprite emitters" },
            SingleRow{ KernelKind::Integrate, "fogintegrate.comp.spv", "fog integrate" },
        };

        /// How many kernels a frame draws with: a stage's each, the froxels', and the ones no tuple changes.
        constexpr auto sDrawing = static_cast<std::uint32_t>(sStages.size() + 1 + sSingles.size());

        /// Every module a kernel runs, each once: the stages' rows', and the others beside them.
        std::vector<std::string_view> everyModule()
        {
            std::vector<std::string_view> modules{ sScatterModule };
            for (const SingleRow& row : sSingles)
                modules.push_back(row.mModule);
            for (const StageRow& row : sStages)
                if (std::ranges::find(modules, row.mModule) == modules.end())
                    modules.push_back(row.mModule);
            return modules;
        }

        /// One word per `constant_id` for `tuple`, with nothing counted, no mask written and no stage named.
        constexpr std::array<std::uint32_t, Shaders::SPEC_COUNT> wordsOf(const TraceTuple tuple)
        {
            std::array<std::uint32_t, Shaders::SPEC_COUNT> words{};
            words[Shaders::SPEC_HAS_SEA] = tuple.mSea ? 1u : 0u;
            words[Shaders::SPEC_HAS_MAPS] = tuple.hasMaps() ? 1u : 0u;
            words[Shaders::SPEC_HAS_RELIEF] = tuple.hasRelief() ? 1u : 0u;
            return words;
        }

        /// The words of the whole tuple, which the kernels made once and not a tuple run under: the whole tuple
        /// computes what each would, since a constant a tuple sets false stands in front of a runtime test that
        /// already answers no (`variants.glsl`). Handed those words and not left to the GLSL's defaults, so that no
        /// constant a module reads takes a default in silence (`specializationDisagreement`).
        constexpr std::array<std::uint32_t, Shaders::SPEC_COUNT> sWholeTuple = wordsOf(TraceTuple{});

        bool reads(const std::span<const ModuleSpecConstant> module, const std::uint32_t id)
        {
            return std::ranges::any_of(module, [id](const ModuleSpecConstant& constant) { return constant.mId == id; });
        }

        /// The tuple whose kernel `stage` runs for `tuple`, its module reading the constants `module`: every
        /// constant it does not read set as the full tuple sets it.
        TraceTuple canonicalOf(
            const std::span<const ModuleSpecConstant> module, const Stage stage, const TraceTuple tuple)
        {
            // **The trace and the water's stage read the maps in every tuple**: they resolve no surface, so the maps
            // cost them no register (`docs/research/2026-11-19-one-kernel-registers.md`), and the lobe's channels are
            // theirs to write, which a tile's kernel with no maps leaves as they are (`stageClassOf`).
            const bool maps = tuple.hasMaps() || !reads(module, Shaders::SPEC_HAS_MAPS) || stage == Stage::Visibility
                || stage == Stage::Water;
            const bool relief = reads(module, Shaders::SPEC_HAS_RELIEF) ? tuple.hasRelief() : maps;
            return TraceTuple{
                .mSea = tuple.mSea || !reads(module, Shaders::SPEC_HAS_SEA),
                .mClass = !maps ? StageClass::Plain
                    : relief    ? StageClass::Relief
                                : StageClass::Maps,
            };
        }

        /// Whether a stage of the canonical tuples `canonical` has a kernel a tuple, or one every tuple runs.
        bool tupled(const std::array<std::uint8_t, TraceTuple::sCount>& canonical)
        {
            return std::ranges::any_of(canonical, [](const std::uint8_t at) { return at != TraceTuple{}.index(); });
        }
    }

    struct TraceKernels::Slot
    {
        KernelKind mKind = KernelKind::Stage;

        /// A stage's row of `sStages`, for a stage's kernel.
        std::uint8_t mStage = 0;

        /// The tuple the kernel is made of, by its index: a stage's canonical one, and the froxels' by its sea.
        std::uint8_t mTuple = 0;

        friend bool operator==(const Slot&, const Slot&) = default;
    };

    TraceKernels::TraceKernels(const Device& device, const TraceLayouts& layouts, const KernelOptions& options)
        : mDevice(device)
        , mLayouts(layouts)
        , mOptions(options)
        , mDrawn(mDrawnPromise.get_future().share())
    {
        // Off the caller's thread, because the full tuple takes ten seconds cold and every tuple a minute.
        const std::uint32_t count = sDrawing + (options.mSpecialize ? TraceTuple::sCount - 1 : 0);
        mCompiling.start("kernel compile", count, [this](const std::stop_token& stop, Job& job) {
            try
            {
                compileDrawing(stop, job);
            }
            catch (...)
            {
                mDrawnPromise.set_exception(std::current_exception());
                throw;
            }
            mDrawnPromise.set_value();

            if (mOptions.mSpecialize)
                compileTuples(stop, job);
            mCode.reset();
        });
    }

    void TraceKernels::compileDrawing(const std::stop_token& stop, Job& job)
    {
        const std::vector<std::string_view> modules = everyModule();
        mCode.emplace(mDevice, modules);

        for (std::size_t stage = 0; stage < sStages.size(); ++stage)
            for (std::uint32_t tuple = 0; tuple < TraceTuple::sCount; ++tuple)
                mCanonical[stage][tuple] = static_cast<std::uint8_t>(canonicalOf(
                    mCode->specConstantsOf(sStages[stage].mModule), static_cast<Stage>(stage), TraceTuple::at(tuple))
                        .index());
        assert(!reads(mCode->specConstantsOf(sScatterModule), Shaders::SPEC_HAS_MAPS)
            && "the froxels' kernel reads the maps, and is made a sea alone");
        assert(!reads(mCode->specConstantsOf(sScatterModule), Shaders::SPEC_HAS_RELIEF)
            && "the froxels' kernel reads the relief, and is made a sea alone");

        const auto whole = static_cast<std::uint8_t>(TraceTuple{}.index());
        std::vector<Slot> slots;
        slots.reserve(sDrawing);
        for (std::size_t stage = 0; stage < sStages.size(); ++stage)
            slots.push_back(Slot{ .mKind = KernelKind::Stage,
                .mStage = static_cast<std::uint8_t>(stage),
                .mTuple = mCanonical[stage][whole] });
        slots.push_back(Slot{ .mKind = KernelKind::Scatter, .mTuple = whole });

        // Queued after the stages, which take seconds a kernel where these take tens of milliseconds: a hand takes
        // up whatever is next.
        for (const SingleRow& single : sSingles)
            slots.push_back(Slot{ .mKind = single.mKind, .mTuple = whole });

        // The layers report on the thread that made the call, and the log files by thread, so a hand's validation
        // error is filed under the thread that asked for these kernels: one left under a hand is one nobody
        // collects.
        runInParallel(
            "compile hand", slots.size(), Hands::Every, stop,
            [caller = mCaller, log = mDevice.getLogical().getValidationLog()] { return AdoptedThread(log, caller); },
            [&](const std::size_t at) {
                make(slots[at]);
                job.advance();
            });

        // A table stopped half way is not one to answer a wait with.
        if (stop.stop_requested())
            throw std::runtime_error("the kernel compile was stopped");
        mMade[whole].store(true, std::memory_order_release);
    }

    void TraceKernels::compileTuples(const std::stop_token& stop, Job& job)
    {
        // Every kernel a tuple names that the drawing set did not make, each once, with the tuples that wait on it:
        // a kernel two tuples read alike is one turn's.
        std::vector<Slot> slots;
        std::vector<std::uint8_t> waiting;
        std::array<std::atomic<std::uint32_t>, TraceTuple::sCount> left{};
        const auto name = [&](const Slot& slot, const std::uint32_t tuple) {
            // By a predicate and not by the value: Clang calls three bytes with a defaulted `==` trivially
            // equality comparable, which sends MSVC's `find` to its vectorized search, and that one refuses an
            // element of any size but 1, 2, 4 or 8 bytes at the build.
            auto found = static_cast<std::size_t>(
                std::ranges::find_if(slots, [&](const Slot& named) { return named == slot; }) - slots.begin());
            if (found == slots.size())
            {
                slots.push_back(slot);
                waiting.push_back(0);
            }
            if ((waiting[found] & (1u << tuple)) == 0)
            {
                waiting[found] = static_cast<std::uint8_t>(waiting[found] | (1u << tuple));
                left[tuple].fetch_add(1, std::memory_order_relaxed);
            }
        };

        const std::uint32_t whole = TraceTuple{}.index();
        for (std::uint32_t at = 0; at < TraceTuple::sCount; ++at)
        {
            if (at == whole)
                continue;

            const TraceTuple tuple = TraceTuple::at(at);
            for (std::size_t stage = 0; stage < sStages.size(); ++stage)
            {
                const std::uint8_t canonical = mCanonical[stage][at];
                if (madeFor(sStages[stage].mWhen, tuple) && mStages[stage][canonical] == nullptr)
                    name(Slot{ .mKind = KernelKind::Stage,
                             .mStage = static_cast<std::uint8_t>(stage),
                             .mTuple = canonical },
                        at);
            }
            if (!tuple.mSea)
                name(Slot{ .mKind = KernelKind::Scatter,
                         .mTuple = static_cast<std::uint8_t>(TraceTuple{ .mSea = false }.index()) },
                    at);
        }

        const auto land = [&](const std::uint32_t tuple) {
            mMade[tuple].store(true, std::memory_order_release);
            job.advance();
        };
        for (std::uint32_t at = 0; at < TraceTuple::sCount; ++at)
            if (at != whole && left[at].load(std::memory_order_relaxed) == 0)
                land(at);

        // **The tuple a frame waits on first**, asked at every turn, since the frame that wants one comes after
        // the turns began; every other kernel in the tuples' order. Each turn claims one kernel and every kernel is
        // one turn's, so no turn finds none.
        const std::unique_ptr<std::atomic<bool>[]> claimed = std::make_unique<std::atomic<bool>[]>(slots.size());
        const auto take = [&](const std::size_t at) {
            return !claimed[at].load(std::memory_order_relaxed)
                && !claimed[at].exchange(true, std::memory_order_acq_rel);
        };
        const auto claim = [&]() -> std::size_t {
            const std::uint32_t wanted = mWanted.load(std::memory_order_relaxed);
            if (wanted < TraceTuple::sCount)
                for (std::size_t at = 0; at < slots.size(); ++at)
                    if ((waiting[at] & (1u << wanted)) != 0 && take(at))
                        return at;
            for (std::size_t at = 0; at < slots.size(); ++at)
                if (take(at))
                    return at;
            Crash::fatal("a turn of the tuple compile found no kernel left to make");
        };

        // On half the hands: the game runs meanwhile, and half the processors are its. A kernel a turn, so a stop
        // waits for one compile and not a tuple's, and a tuple is made when the last kernel it names lands.
        runInParallel(
            "tuple hand", slots.size(), Hands::Half, stop,
            [caller = mCaller, log = mDevice.getLogical().getValidationLog()] { return AdoptedThread(log, caller); },
            [&](std::size_t) {
                const std::size_t at = claim();
                make(slots[at]);
                for (std::uint32_t tuple = 0; tuple < TraceTuple::sCount; ++tuple)
                    if ((waiting[at] & (1u << tuple)) != 0 && left[tuple].fetch_sub(1, std::memory_order_acq_rel) == 1)
                        land(tuple);
            });

        if (stop.stop_requested())
            throw std::runtime_error("the tuple compile was stopped");
    }

    void TraceKernels::make(const Slot& slot)
    {
        const TraceTuple tuple = TraceTuple::at(slot.mTuple);
        const auto launch = [&](const std::string_view module, const std::string_view name,
                                const std::span<const std::uint32_t> words) {
            return std::make_unique<TracePipeline<NoConstants>>(mDevice, *mCode,
                TracePipelineSpec{
                    .mLayout = mLayouts.mLaunches, .mRaygen = module, .mName = name, .mSpecialization = words });
        };

        const auto dispatch = [&](const std::string_view module, const std::string_view name,
                                  const std::span<const std::uint32_t> words, const SubgroupSize lanes) {
            return std::make_unique<ComputePipeline<Shaders::StageConstants>>(mDevice, *mCode,
                ComputePipelineSpec{ .mLayout = mLayouts.mStages,
                    .mModule = module,
                    .mName = name,
                    .mSpecialization = words,
                    .mLanes = lanes });
        };

        // The row of a kernel no tuple changes, which says what it runs and what it is listed as.
        const auto single = [&]() -> const SingleRow& {
            const auto row = std::ranges::find(sSingles, slot.mKind, &SingleRow::mKind);
            assert(row != sSingles.end() && "a stage's kernel or the froxels' asked for a single kernel's row");
            return *row;
        };

        switch (slot.mKind)
        {
            case KernelKind::Stage:
            {
                const StageRow& row = sStages[slot.mStage];
                const auto stage = static_cast<Stage>(slot.mStage);

                // The volume traces no primary ray and so adds no miss, but every stage's stores are a boundary the
                // finiteness count watches, so each counts under the same word.
                std::array<std::uint32_t, Shaders::SPEC_COUNT> words = wordsOf(tuple);
                words[Shaders::SPEC_COUNTING] = mOptions.mCounting ? 1u : 0u;
                words[Shaders::SPEC_UPSCALE_MASKS] = mOptions.mMasks == UpscaleMasks::Written ? 1u : 0u;
                words[Shaders::SPEC_WATER_STAGE] = stage == Stage::Water ? 1u : 0u;
                const std::string name
                    = tupled(mCanonical[slot.mStage]) ? tuple.describe(row.mName) : std::string(row.mName);

                // 32 lanes for a stage that traces (`SubgroupSize`); the lamp lists' tiles trace nothing and are no
                // multiple of it across.
                mStages[slot.mStage][slot.mTuple] = std::make_unique<ComputePipeline<Shaders::StageConstants>>(mDevice,
                    *mCode,
                    ComputePipelineSpec{ .mLayout = mLayouts.mStages,
                        .mModule = row.mModule,
                        .mName = name,
                        .mSpecialization = words,
                        .mLanes = row.mRuns == StageRuns::LampTiles ? SubgroupSize::Driver : SubgroupSize::ThirtyTwo });
                return;
            }
            case KernelKind::Scatter:
            {
                std::array<std::uint32_t, Shaders::SPEC_COUNT> words = wordsOf(tuple);
                words[Shaders::SPEC_COUNTING] = mOptions.mCounting ? 1u : 0u;
                words[Shaders::SPEC_UPSCALE_MASKS] = mOptions.mMasks == UpscaleMasks::Written ? 1u : 0u;
                mScatter[tuple.mSea ? 1 : 0] = dispatch(
                    sScatterModule, tuple.mSea ? "fog scatter sea" : "fog scatter", words, SubgroupSize::ThirtyTwo);
                return;
            }
            case KernelKind::Depth:
                mDepth = dispatch(single().mModule, single().mName, sWholeTuple, SubgroupSize::ThirtyTwo);
                return;
            case KernelKind::Shelter:
                mSpriteShelter = launch(single().mModule, single().mName, sWholeTuple);
                return;
            case KernelKind::Emitters:
                mSpriteEmitters = launch(single().mModule, single().mName, sWholeTuple);
                return;
            case KernelKind::Composite:
                mSpriteComposite = std::make_unique<TracePipeline<Shaders::PuffConstants>>(mDevice, *mCode,
                    TracePipelineSpec{ .mLayout = mLayouts.mComposite,
                        .mRaygen = single().mModule,
                        .mName = single().mName,
                        .mSpecialization = sWholeTuple });
                return;
            case KernelKind::Integrate:
                mIntegrate = dispatch(single().mModule, single().mName, sWholeTuple, SubgroupSize::Driver);
                return;
        }
    }

    bool TraceKernels::isMade(const TraceTuple tuple) const
    {
        return mMade[tuple.index()].load(std::memory_order_acquire);
    }

    TraceTuple TraceKernels::tupleFor(const TraceSubject& subject) const
    {
        mDrawn.get();

        const TraceTuple wanted = TraceTuple::resolve(subject);
        if (isMade(wanted))
            return wanted;

        mWanted.store(wanted.index(), std::memory_order_relaxed);
        return TraceTuple{};
    }

    JobProgress TraceKernels::await(const KernelSet set, const std::chrono::milliseconds patience) const
    {
        // **The drawing set's failure is every set's, from the moment it is known**: the job that threw it states
        // its own failure only once the throw has left it, and a bounded ask in between read a compile still running
        // and threw nothing.
        if (mDrawn.wait_for(std::chrono::milliseconds::zero()) == std::future_status::ready)
            mDrawn.get();

        if (set == KernelSet::Every || !mOptions.mSpecialize)
            return mCompiling.waitFor(patience);

        if (mDrawn.wait_for(patience) == std::future_status::ready)
        {
            mDrawn.get();
            return JobProgress{ .mMade = sDrawing, .mCount = sDrawing };
        }
        return JobProgress::of(mCompiling.waitFor(std::chrono::milliseconds::zero()).mMade, sDrawing, false);
    }

    const ComputePipeline<Shaders::StageConstants>& TraceKernels::stage(const Stage stage, const TraceTuple tuple) const
    {
        assert(isMade(tuple) && "a kernel read of a tuple no wait saw made");
        const auto at = static_cast<std::size_t>(stage);
        const StagePipeline& held = mStages[at][mCanonical[at][tuple.index()]];
        assert(held != nullptr && "a stage's kernel of a tuple no frame of which records the stage");
        return *held;
    }

    const ComputePipeline<Shaders::StageConstants>& TraceKernels::stage(
        const Stage stage, const TraceTuple frame, const StageClass kind) const
    {
        const TraceTuple own = frame.forClass(kind);
        return this->stage(stage, isMade(own) ? own : frame);
    }

    const ComputePipeline<Shaders::StageConstants>& TraceKernels::fogIntegrate() const
    {
        assert(isMade(TraceTuple{}) && "a kernel read before the drawing set stood");
        return *mIntegrate;
    }

    const ComputePipeline<Shaders::StageConstants>& TraceKernels::fogDepth() const
    {
        assert(isMade(TraceTuple{}) && "a kernel read before the drawing set stood");
        return *mDepth;
    }

    const ComputePipeline<Shaders::StageConstants>& TraceKernels::fogScatter(const TraceTuple tuple) const
    {
        assert(isMade(tuple) && "a kernel read of a tuple no wait saw made");
        return *mScatter[tuple.mSea ? 1 : 0];
    }

    const TracePipeline<NoConstants>& TraceKernels::launch(const Launch launch) const
    {
        assert(isMade(TraceTuple{}) && "a kernel read before the drawing set stood");
        switch (launch)
        {
            case Launch::SpriteShelter:
                return *mSpriteShelter;
            case Launch::SpriteEmitters:
                break;
        }
        return *mSpriteEmitters;
    }

    const TracePipeline<Shaders::PuffConstants>& TraceKernels::spriteComposite() const
    {
        assert(isMade(TraceTuple{}) && "a kernel read before the drawing set stood");
        return *mSpriteComposite;
    }

    void TraceKernels::list(std::vector<NamedKernel>& out) const
    {
        mCompiling.wait();

        const std::uint32_t whole = TraceTuple{}.index();
        for (std::size_t stage = 0; stage < sStages.size(); ++stage)
        {
            const StageRow& row = sStages[stage];
            const bool each = tupled(mCanonical[stage]);
            for (std::uint32_t at = 0; at < TraceTuple::sCount; ++at)
            {
                const TraceTuple tuple = TraceTuple::at(at);
                if (isMade(tuple) && madeFor(row.mWhen, tuple) && (each || at == whole))
                    out.push_back(NamedKernel{ row.mName, mStages[stage][mCanonical[stage][at]].get(), at });
            }
        }
        for (const bool sea : { false, true })
            if (const StagePipeline& scatter = mScatter[sea ? 1 : 0]; scatter != nullptr)
                out.push_back(NamedKernel{ "fog scatter", scatter.get(), TraceTuple{ .mSea = sea }.index() });
        const auto singleOf = [&](const KernelKind kind) -> const Pipeline* {
            switch (kind)
            {
                case KernelKind::Depth:
                    return mDepth.get();
                case KernelKind::Composite:
                    return mSpriteComposite.get();
                case KernelKind::Shelter:
                    return mSpriteShelter.get();
                case KernelKind::Emitters:
                    return mSpriteEmitters.get();
                case KernelKind::Integrate:
                    return mIntegrate.get();
                case KernelKind::Stage:
                case KernelKind::Scatter:
                    break;
            }
            assert(false && "a single kernel's row that names a stage's kernel or the froxels'");
            return nullptr;
        };
        for (const SingleRow& row : sSingles)
            out.push_back(NamedKernel{ row.mName, singleOf(row.mKind), whole });
    }
}
