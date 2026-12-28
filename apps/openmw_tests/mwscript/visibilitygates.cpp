#include <cstddef>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <map>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/openmw/mwscript/visibilitygates.hpp>
#include <apps/openmw/mwscript/visibilityrun.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <components/compiler/context.hpp>
#include <components/compiler/extensions.hpp>
#include <components/compiler/extensions0.hpp>
#include <components/compiler/fileparser.hpp>
#include <components/compiler/scanner.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadacti.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/esm3/loadscpt.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/interpreter/program.hpp>
#include <components/misc/strings/algorithm.hpp>
#include <components/misc/strings/lower.hpp>
#include <components/terrain/pagedcellref.hpp>

#include "testutils.hpp"

namespace
{
    using namespace MWScriptTesting;

    using Terrain::GateState;

    // Vanilla Morrowind's own, word for word: a stage of the player's stronghold, and the
    // Ghostfence.
    constexpr std::string_view sStageScript = R"(begin Strong1_Construct

;enables phase one construction clutter for the stronghold

if ( Stronghold ==  1 )

	if ( GetDisabled == 1 )
		enable
	endif

else

	if ( GetDisabled == 0 )
		disable
	endif

endif

end Strong1_Construct
)";

    constexpr std::string_view sFenceScript = R"(Begin GhostfenceScript

if ( GetDisabled == 1 )
	Return
endif

;this journal entry gets set when heart is wacked and akul falls apart
if ( GetJournalIndex, C3_DestroyDagoth >= 20 )
	Disable
	stopsound "ghostgate sound"

else

	if ( CellChanged == 0 )
		if ( GetSoundPlaying "ghostgate sound" == 0 )
			playloopsound3dvp "ghostgate sound" 1.0 1.0
		endif
	endif

endif

End
)";

    /// A compiler context that knows the globals and the reference the scripts here name.
    class GlobalsContext final : public TestCompilerContext
    {
    public:
        char getGlobalType(const std::string& name) const override
        {
            using Misc::StringUtils::ciEqual;
            if (ciEqual(name, "gamehour"))
                return 'f';
            if (ciEqual(name, "tally"))
                return 'l';
            return ciEqual(name, "stronghold") || ciEqual(name, "flag") ? 's' : ' ';
        }

        bool isId(const ESM::RefId& name) const override
        {
            return name == "player" || name == "plank" || name == "plank_b";
        }
    };

    class FakeReads final : public MWScript::VisibilityReads
    {
    public:
        char getGlobalType(std::string_view name) const override
        {
            if (mFloats.contains(name))
                return 'f';
            if (mLongs.contains(name))
                return 'l';
            return mGlobals.contains(name) ? 's' : ' ';
        }

        std::int32_t getGlobalInt(std::string_view name) const override
        {
            if (const auto found = mLongs.find(name); found != mLongs.end())
                return found->second;
            const auto found = mGlobals.find(name);
            return found != mGlobals.end() ? found->second : 0;
        }

        float getGlobalFloat(std::string_view name) const override
        {
            const auto found = mFloats.find(name);
            return found != mFloats.end() ? found->second : static_cast<float>(getGlobalInt(name));
        }

        std::int32_t getJournalIndex(const ESM::RefId& quest) const override
        {
            const auto found = mJournal.find(quest);
            return found != mJournal.end() ? found->second : 0;
        }

        /// Both as the game compares them, without regard to case: a name a script spells in its own
        /// case reads the entry a test wrote in lower case, whatever spelling the process interned first.
        std::map<std::string, std::int32_t, Misc::StringUtils::CiComp> mGlobals;
        std::map<std::string, std::int32_t, Misc::StringUtils::CiComp> mLongs;
        std::map<std::string, float, Misc::StringUtils::CiComp> mFloats;
        std::map<ESM::RefId, std::int32_t> mJournal;
    };

    struct Compiled
    {
        Interpreter::Program mProgram;
        Compiler::Locals mLocals;
    };

    class VisibilityGatesTest : public ::testing::Test
    {
    public:
        VisibilityGatesTest()
            : mParser(mErrors, mContext)
        {
            Compiler::registerExtensions(mExtensions);
            mContext.setExtensions(&mExtensions);
        }

        Compiled compile(std::string_view text)
        {
            mParser.reset();
            mErrors.reset();
            std::istringstream input{ std::string(text) };
            Compiler::Scanner scanner(mErrors, input, mContext.getExtensions());
            scanner.scan(mParser);
            EXPECT_TRUE(mErrors.isGood()) << text;
            return Compiled{ .mProgram = mParser.getProgram(), .mLocals = mParser.getLocals() };
        }

        GateState run(std::string_view text, std::vector<MWScript::VisibilityInput>& inputs)
        {
            const Compiled compiled = compile(text);
            inputs.clear();
            return mRun.run(scriptOf(compiled), mReads, inputs, mNamed);
        }

        static MWScript::VisibilityScript scriptOf(
            const Compiled& compiled, std::span<const MWScript::VisibilityLocal> writtenOutside = {})
        {
            return MWScript::VisibilityScript{
                .mProgram = &compiled.mProgram, .mLocals = &compiled.mLocals, .mWrittenOutside = writtenOutside
            };
        }

        /// What the last `run` left the one name it toggled, or nothing where it named none.
        std::optional<GateState> plank() const
        {
            if (mNamed.empty())
                return std::nullopt;
            EXPECT_EQ(mNamed.size(), 1u);
            EXPECT_EQ(mNamed[0].mName, ESM::RefId::stringRefId("plank"));
            return mNamed[0].mState;
        }

        /// A gates build's scripts, compiled here from the store's text and kept for the gates.
        class Kept final : public MWScript::GateScripts
        {
        public:
            Kept(VisibilityGatesTest& test, const MWWorld::ESMStore& store)
                : mTest(test)
                , mStore(store)
            {
            }

            std::optional<MWScript::GateScript> compiled(const ESM::RefId& id) override
            {
                const ESM::Script* record = mStore.get<ESM::Script>().search(id);
                if (record == nullptr)
                    return std::nullopt;
                const Compiled& kept = mKept.emplace_back(mTest.compile(record->mScriptText));
                return MWScript::GateScript{ .mProgram = &kept.mProgram, .mLocals = &kept.mLocals };
            }

        private:
            VisibilityGatesTest& mTest;
            const MWWorld::ESMStore& mStore;
            std::deque<Compiled> mKept;
        };

        void expectHourly(std::string_view text, float from, GateState atNineteenSeven);

        TestErrorHandler mErrors;
        GlobalsContext mContext;
        Compiler::Extensions mExtensions;
        Compiler::FileParser mParser;
        MWScript::VisibilityRun mRun;
        FakeReads mReads;
        std::vector<MWScript::VisibilityNamed> mNamed;
    };

    /// **A long global is read whole**: a float holds no integer past 2^24 = 16777216 exactly, so 16777217 read
    /// through one is 16777216, and 2147483647 is 2147483648, which no long holds.
    TEST_F(VisibilityGatesTest, aLongGlobalIsReadWhole)
    {
        std::vector<MWScript::VisibilityInput> inputs;
        const auto closedAt = [&](std::string_view literal) {
            return run("begin s\nif ( tally == " + std::string(literal) + " )\ndisable\nendif\nend s\n", inputs);
        };

        mReads.mLongs["tally"] = 16777216;
        EXPECT_EQ(closedAt("16777217"), GateState::Open);
        mReads.mLongs["tally"] = 16777217;
        EXPECT_EQ(closedAt("16777217"), GateState::Closed);
        ASSERT_EQ(inputs.size(), 1u);
        EXPECT_EQ(inputs[0].mValue, 16777217.0);

        mReads.mLongs["tally"] = 2147483647;
        EXPECT_EQ(closedAt("2147483647"), GateState::Closed);
        ASSERT_EQ(inputs.size(), 1u);
        EXPECT_EQ(inputs[0].mValue, 2147483647.0);
    }

    /// **A run answers what a reference's frames in an active cell would leave it as.** A
    /// stronghold's stage is up where the global names its stage and down everywhere else, and
    /// says it read the global; the Ghostfence stands until the heart is struck — whether the cell
    /// just changed and whether its sound plays decide only the sound — and once the journal
    /// passes 20 it is down.
    TEST_F(VisibilityGatesTest, aRunAnswersWhatTheReferencesFramesInAnActiveCellWouldLeaveItAs)
    {
        std::vector<MWScript::VisibilityInput> inputs;

        struct Row
        {
            std::int32_t mStronghold;
            GateState mState;
        };
        for (const Row& row : { Row{ 0, GateState::Closed }, Row{ 1, GateState::Open }, Row{ 2, GateState::Closed } })
        {
            mReads.mGlobals["stronghold"] = row.mStronghold;
            EXPECT_EQ(run(sStageScript, inputs), row.mState) << "Stronghold " << row.mStronghold;
            ASSERT_EQ(inputs.size(), 1u);
            EXPECT_EQ(inputs[0].mSource, MWScript::VisibilitySource::Global);
            EXPECT_EQ(inputs[0].mId, ESM::RefId::stringRefId("stronghold"));
            EXPECT_EQ(inputs[0].mValue, row.mStronghold);
        }

        mReads.mJournal[ESM::RefId::stringRefId("c3_destroydagoth")] = 10;
        EXPECT_EQ(run(sFenceScript, inputs), GateState::Open) << "the heart is not struck";
        ASSERT_EQ(inputs.size(), 1u) << "read under every answer to the cell change and the sound, and kept once";
        EXPECT_EQ(inputs[0].mSource, MWScript::VisibilitySource::Journal);
        EXPECT_EQ(inputs[0].mId, ESM::RefId::stringRefId("c3_destroydagoth"));
        EXPECT_EQ(inputs[0].mValue, 10);

        mReads.mJournal[ESM::RefId::stringRefId("c3_destroydagoth")] = 20;
        EXPECT_EQ(run(sFenceScript, inputs), GateState::Closed) << "struck: down, whatever the sound";
    }

    /// **A run goes on frame after frame until a frame leaves it as it found it.** A script that
    /// sets a local and returns takes its reference down on the second frame, which one frame
    /// answered `Open`; a global the run wrote stands for the frames after; a script that counts
    /// or toggles never settles, and stands by a history only its cell has.
    TEST_F(VisibilityGatesTest, aRunGoesOnFrameAfterFrameUntilTheScriptSettles)
    {
        std::vector<MWScript::VisibilityInput> inputs;
        EXPECT_EQ(run("begin s\nshort done\nif ( done == 0 )\nset done to 1\nreturn\nendif\ndisable\nend s\n", inputs),
            GateState::Closed)
            << "down on its second frame";

        mReads.mGlobals["flag"] = 0;
        EXPECT_EQ(
            run("begin s\nif ( flag == 0 )\nset flag to 1\nreturn\nendif\ndisable\nend s\n", inputs), GateState::Closed)
            << "the run's own write stands for the next frame";
        ASSERT_EQ(inputs.size(), 1u);
        EXPECT_EQ(inputs[0].mValue, 0) << "the game's value, read once";

        EXPECT_EQ(run("begin s\nshort count\nset count to ( count + 1 )\nend s\n", inputs), GateState::Undecided)
            << "a count never repeats a frame";
        EXPECT_EQ(run("begin s\nif ( GetDisabled == 1 )\nenable\nelse\ndisable\nendif\nend s\n", inputs),
            GateState::Undecided)
            << "a toggle stands one way on one frame and the other on the next";
        EXPECT_EQ(
            run("begin s\nshort done\nif ( done == 0 )\nset done to 1\n\"plank\"->disable\nendif\nend s\n", inputs),
            GateState::Open);
        EXPECT_EQ(plank(), GateState::Closed) << "a name's last word stands once the script settles";

        // **A run again goes to the heap for nothing**: the gate runs on the frame the story moves,
        // and every way's locals, writes and names are the run's own members, refilled; a global
        // is read by its id, which keeps no string of its own.
        const Compiled settling = compile(
            "begin s\nshort done\nif ( done == 0 )\nset done to 1\nset flag to 2\nreturn\nendif\nif ( flag == 2 )\n"
            "\"plank\"->disable\nendif\ndisable\nend s\n");
        static_cast<void>(mRun.run(scriptOf(settling), mReads, inputs, mNamed));
        inputs.clear();
        GateState settled = GateState::Open;
        EXPECT_EQ(
            Rtx::Testing::allocationsIn([&] { settled = mRun.run(scriptOf(settling), mReads, inputs, mNamed); }), 0u);
        EXPECT_EQ(settled, GateState::Closed);
        EXPECT_EQ(plank(), GateState::Closed);
    }

    /// **A broken contract is not an answer.** A program run with locals other than the ones it
    /// was compiled with reads a local that is not there, which is a fault of the code that handed
    /// them over: it ends the run, where a handler for every exception made it `Undecided`.
    TEST_F(VisibilityGatesTest, aProgramRunWithoutItsLocalsIsAFaultAndNotAnAnswer)
    {
        const Compiled compiled = compile("begin gate\nshort count\nif ( count == 0 )\n  disable\nendif\nend\n");
        std::vector<MWScript::VisibilityInput> inputs;
        const Compiler::Locals none;
        EXPECT_THROW(
            static_cast<void>(mRun.run(
                MWScript::VisibilityScript{ .mProgram = &compiled.mProgram, .mLocals = &none, .mWrittenOutside = {} },
                mReads, inputs, mNamed)),
            std::out_of_range);
    }

    /// **Nothing a run does reaches the game, and what it cannot see it does not guess.** A global
    /// a run sets is its own and read back as set, and only the read before the write is an
    /// input; `GetDisabled` reads the run's own answer; an activation decides nothing where the
    /// reference stands the same either way, and leaves it undecided where it does not; an
    /// instruction nobody modelled is undecided too — but only on the path the run takes. A name
    /// the script enables or disables is decided apart from the reference: by its last word, on
    /// every path alike, and undecided where a path leaves it alone or another says otherwise.
    TEST_F(VisibilityGatesTest, aRunKeepsWhatItWritesAndDoesNotGuessWhatItCannotSee)
    {
        std::vector<MWScript::VisibilityInput> inputs;
        mReads.mGlobals["flag"] = 0;

        EXPECT_EQ(
            run("begin s\nif ( flag == 0 )\nset flag to 1\nendif\nif ( flag == 1 )\ndisable\nendif\nend s\n", inputs),
            GateState::Closed);
        EXPECT_EQ(mReads.mGlobals["flag"], 0) << "the game's global is untouched";
        ASSERT_EQ(inputs.size(), 1u) << "the read after the write is the run's own";
        EXPECT_EQ(inputs[0].mValue, 0);

        EXPECT_EQ(run("begin s\ndisable\nif ( GetDisabled == 1 )\nenable\nendif\nend s\n", inputs), GateState::Open);
        EXPECT_EQ(run("begin s\nif ( OnActivate == 1 )\ndisable\nendif\nend s\n", inputs), GateState::Undecided)
            << "taken down by an activation only its cell has seen";
        EXPECT_EQ(run("begin s\ndisable\nif ( OnActivate == 1 )\nmessagebox \"closed\"\nendif\nend s\n", inputs),
            GateState::Closed)
            << "an activation that only shows a message";
        EXPECT_EQ(run("begin s\nif ( CellChanged == 1 )\nif ( OnActivate == 1 )\nenable\nendif\nendif\ndisable\n"
                      "end s\n",
                      inputs),
            GateState::Closed)
            << "an event asked only under another's answer is tried too, and still decides nothing";
        EXPECT_EQ(
            run("begin s\nif ( CellChanged == 1 )\nif ( OnActivate == 1 )\ndisable\nendif\nendif\nend s\n", inputs),
            GateState::Undecided)
            << "and where it does decide, under that answer alone, the run says so";
        EXPECT_EQ(run("begin s\nif ( flag == 0 )\nlock 50\nendif\nend s\n", inputs), GateState::Undecided)
            << "an instruction the run does not model, on its path";
        EXPECT_EQ(run("begin s\nif ( flag == 1 )\nlock 50\nendif\ndisable\nend s\n", inputs), GateState::Closed)
            << "the same instruction off its path";
        EXPECT_EQ(run("begin s\nif ( MenuMode == 1 )\nreturn\nendif\nstopscript s\nend s\n", inputs), GateState::Open)
            << "a menu and a stopped script say nothing of the reference, which stands as the files have it";
        EXPECT_EQ(
            run("begin s\nif ( MenuMode == 1 )\nreturn\nendif\nif ( flag == 0 )\ndisable\nendif\nend s\n", inputs),
            GateState::Closed)
            << "the distance is seen with the menus closed: a script that waits out a menu still decides, as "
               "Solstheim's standing stones do";
        EXPECT_EQ(run("begin s\n\"plank\"->enable\ndisable\nend s\n", inputs), GateState::Closed)
            << "another reference enabled by name says nothing of this one";
        EXPECT_EQ(plank(), GateState::Open) << "and is enabled";
        run("begin s\n\"plank\"->disable\n\"plank\"->enable\nend s\n", inputs);
        EXPECT_EQ(plank(), GateState::Open) << "the last word";
        EXPECT_EQ(run("begin s\nif ( OnActivate == 1 )\n\"plank\"->disable\nendif\nend s\n", inputs), GateState::Open);
        EXPECT_EQ(plank(), GateState::Undecided) << "a path that leaves it alone leaves it to its history";
        run("begin s\nif ( CellChanged == 1 )\n\"plank\"->enable\nelse\n\"plank\"->disable\nendif\nend s\n", inputs);
        EXPECT_EQ(plank(), GateState::Undecided) << "two paths that say otherwise";
        run("begin s\nif ( OnActivate == 1 )\n\"plank\"->disable\nelse\n\"plank\"->disable\nendif\nend s\n", inputs);
        EXPECT_EQ(plank(), GateState::Closed) << "every path alike";
        EXPECT_EQ(run("begin s\n\"plank\"->disable\nlock 50\nend s\n", inputs), GateState::Undecided);
        EXPECT_EQ(plank(), std::nullopt) << "a run that could not finish decides no name";
        EXPECT_EQ(
            run("begin s\nif ( \"plank\"->GetDisabled == 1 )\ndisable\nendif\nend s\n", inputs), GateState::Undecided)
            << "another reference's state is one only its loaded cell has";
    }

    /// A gate exists for the references a script toggles: its own, however many records wear it, and each it
    /// names beside it. Two activators and a door wear the stage's script and share its gate; Thirsk's door
    /// names two planks, a gate each, and the player, an actor the distance never shows, so no gate; an
    /// activator whose script only plays a sound, and one with no script, stand behind none. A plank stands
    /// behind its gate in the door's cell and nowhere else, alone or as one of two planks of a record. A run
    /// reports every gate once, then only a gate whose input moved and whose answer changed; a reset reports
    /// them all again, for the renderers a new game clears.
    TEST_F(VisibilityGatesTest, aScriptGatesWhatItTogglesBesideItAndMovesWithItsInputs)
    {
        MWWorld::ESMStore store;
        const auto script = [&](std::string_view id, std::string_view text) {
            ESM::Script record;
            record.mId = ESM::RefId::stringRefId(id);
            record.mScriptText = std::string(text);
            store.insertStatic(record);
        };
        script("strong1_construct", sStageScript);
        script("ghostfencescript", sFenceScript);
        script("chimes", "begin chimes\nplaysound \"chimes\"\nend chimes\n");
        script("stage_two", "begin stage_two\nif ( Stronghold == 2 )\nenable\nelse\ndisable\nendif\nend stage_two\n");
        script("thirsk",
            "begin thirsk\nif ( GetJournalIndex bm_meadhall < 40 )\n\"plank\"->disable\n\"plank_b\"->disable\nelse\n"
            "\"plank\"->enable\nendif\n\"player\"->disable\nend thirsk\n");

        const auto wears = [](std::string_view id, std::string_view worn) {
            ESM::Activator record;
            record.mId = ESM::RefId::stringRefId(id);
            record.mScript = worn.empty() ? ESM::RefId() : ESM::RefId::stringRefId(worn);
            return record;
        };
        store.insertStatic(wears("stage_a", "strong1_construct"));
        store.insertStatic(wears("stage_b", "strong1_construct"));
        store.insertStatic(wears("chime", "chimes"));
        store.insertStatic(wears("rock", ""));
        store.insertStatic(wears("hall", "stage_two"));
        ESM::Door door;
        door.mId = ESM::RefId::stringRefId("stage_door");
        door.mScript = ESM::RefId::stringRefId("strong1_construct");
        store.insertStatic(door);
        ESM::Door hallDoor;
        hallDoor.mId = ESM::RefId::stringRefId("hall_door");
        hallDoor.mScript = ESM::RefId::stringRefId("thirsk");
        store.insertStatic(hallDoor);
        ESM::Container fence;
        fence.mId = ESM::RefId::stringRefId("fence_crate");
        fence.mScript = ESM::RefId::stringRefId("ghostfencescript");
        store.insertStatic(fence);
        for (const std::string_view plank : { "plank", "plank_b" })
        {
            ESM::Static board;
            board.mId = ESM::RefId::stringRefId(plank);
            store.insertStatic(board);
        }
        store.setUp();

        class FromStore final : public MWScript::GateScripts
        {
        public:
            FromStore(VisibilityGatesTest& test, const MWWorld::ESMStore& store)
                : mTest(test)
                , mStore(store)
            {
            }

            std::optional<MWScript::GateScript> compiled(const ESM::RefId& id) override
            {
                const ESM::Script* record = mStore.get<ESM::Script>().search(id);
                if (record == nullptr)
                    return std::nullopt;
                mKept.push_back(mTest.compile(record->mScriptText));
                ++mCompiled;
                return MWScript::GateScript{ .mProgram = &mKept.back().mProgram, .mLocals = &mKept.back().mLocals };
            }

            std::size_t mCompiled = 0;

        private:
            VisibilityGatesTest& mTest;
            const MWWorld::ESMStore& mStore;
            std::deque<Compiled> mKept;
        };

        FromStore scripts(*this, store);
        MWScript::VisibilityGates gates;
        gates.build(store, scripts);

        EXPECT_EQ(gates.getGateCount(), 5u)
            << "three scripts' own references, and the two planks: the player is no record the distance shows";
        EXPECT_EQ(scripts.mCompiled, 4u) << "the chimes' text names neither instruction, so it is never compiled";

        // The gates of one cell's references, in the order given.
        const auto cell = [&](std::initializer_list<std::string_view> records) {
            std::vector<Terrain::PagedCellRef> refs;
            for (const std::string_view record : records)
                refs.push_back(Terrain::PagedCellRef{ .mRefId = ESM::RefId::stringRefId(record) });
            gates.mark(refs);
            std::vector<std::uint32_t> marked;
            marked.reserve(refs.size());
            for (const Terrain::PagedCellRef& ref : refs)
                marked.push_back(ref.mGate);
            return marked;
        };

        const std::vector<std::uint32_t> worn
            = cell({ "stage_a", "stage_b", "stage_door", "fence_crate", "hall", "chime", "rock", "hall_door" });
        const std::uint32_t stage = worn[0];
        const std::uint32_t ghost = worn[3];
        const std::uint32_t hall = worn[4];
        EXPECT_NE(stage, Terrain::sNoGate);
        EXPECT_NE(ghost, Terrain::sNoGate);
        EXPECT_NE(hall, Terrain::sNoGate);
        EXPECT_NE(stage, ghost);
        EXPECT_EQ(worn[1], stage);
        EXPECT_EQ(worn[2], stage);
        EXPECT_EQ(worn[5], Terrain::sNoGate) << "a script that plays a sound";
        EXPECT_EQ(worn[6], Terrain::sNoGate) << "no script";
        EXPECT_EQ(worn[7], Terrain::sNoGate) << "the door's script names others and leaves the door alone";

        const std::vector<std::uint32_t> beside = cell({ "plank", "hall_door", "plank_b" });
        const std::uint32_t plank = beside[0];
        const std::uint32_t plankB = beside[2];
        EXPECT_NE(plank, Terrain::sNoGate);
        EXPECT_NE(plankB, Terrain::sNoGate);
        EXPECT_NE(plank, plankB);
        EXPECT_EQ(cell({ "plank" })[0], Terrain::sNoGate) << "with no door in its cell";
        EXPECT_EQ(cell({ "plank", "hall_door", "plank" }),
            (std::vector<std::uint32_t>{ Terrain::sNoGate, Terrain::sNoGate, Terrain::sNoGate }))
            << "two planks of one record, and which the door means is the game's to say";

        std::vector<MWScript::GateChange> changes;
        mReads.mGlobals["stronghold"] = 0;
        mReads.mJournal[ESM::RefId::stringRefId("c3_destroydagoth")] = 0;
        gates.update(mReads, changes);
        ASSERT_EQ(changes.size(), 5u) << "every gate, once";

        changes.clear();
        gates.update(mReads, changes);
        EXPECT_TRUE(changes.empty()) << "nothing moved";

        mReads.mGlobals["stronghold"] = 1;
        gates.update(mReads, changes);
        ASSERT_EQ(changes.size(), 1u) << "both stages ran, and the hall's answer did not change";
        EXPECT_EQ(changes[0].mGate, stage);
        EXPECT_EQ(changes[0].mState, GateState::Open);

        changes.clear();
        mReads.mGlobals["stronghold"] = 2;
        gates.update(mReads, changes);
        ASSERT_EQ(changes.size(), 2u) << "the one global moves two gates";
        EXPECT_EQ(changes[0].mGate, stage);
        EXPECT_EQ(changes[0].mState, GateState::Closed);
        EXPECT_EQ(changes[1].mGate, hall);
        EXPECT_EQ(changes[1].mState, GateState::Open);

        changes.clear();
        mReads.mJournal[ESM::RefId::stringRefId("c3_destroydagoth")] = 20;
        gates.update(mReads, changes);
        ASSERT_EQ(changes.size(), 1u);
        EXPECT_EQ(changes[0].mGate, ghost);
        EXPECT_EQ(changes[0].mState, GateState::Closed);

        changes.clear();
        mReads.mJournal[ESM::RefId::stringRefId("bm_meadhall")] = 50;
        gates.update(mReads, changes);
        ASSERT_EQ(changes.size(), 2u) << "the planks";
        EXPECT_EQ(changes[0].mGate, plank);
        EXPECT_EQ(changes[0].mState, GateState::Open);
        EXPECT_EQ(changes[1].mGate, plankB);
        EXPECT_EQ(changes[1].mState, GateState::Undecided) << "left alone on the hall's path past 40";

        changes.clear();
        gates.reset();
        gates.update(mReads, changes);
        EXPECT_EQ(changes.size(), 5u) << "a reset tells every gate again";

        // A report names each script once, where it first appears, with what each of its gates decides. In
        // lower case, since an id is spelled as whichever test made it first spelled it.
        EXPECT_EQ(
            Misc::StringUtils::lowerCase(gates.describe(std::vector<std::uint32_t>{ stage, plank, ghost, plankB })),
            R"("strong1_construct" (its own); "thirsk" ("plank", "plank_b"); "ghostfencescript" (its own))");
        EXPECT_EQ(gates.describe(std::vector<std::uint32_t>{}), "");
    }

    /// **A script that reads the hour runs again where its answer can change, and not on every
    /// frame the hour moves.** A lantern lit past half past seven: at seven it is out, and at 19.7
    /// it is lit — the hour crossed the script's own 19.5. A lantern lit past 19 and 0.6 tests a
    /// sum no literal names: from 19.1 it stays out at 19.7, since no literal of the script lies
    /// between, and is lit as the hour turns. Through the hour after, neither runs again.
    TEST_F(VisibilityGatesTest, aScriptThatReadsTheHourRunsAgainWhereItsAnswerCanChange)
    {
        struct Row
        {
            std::string_view mText;
            float mFrom;
            GateState mAtNineteenSeven;
        };
        for (const Row& row :
            { Row{ "begin evening\nif ( GameHour > 19.5 )\nenable\nelse\ndisable\nendif\nend evening\n", 19.0f,
                  GateState::Open },
                Row{ "begin evening\nif ( GameHour > ( 19 + 0.6 ) )\nenable\nelse\ndisable\nendif\nend evening\n",
                    19.1f, GateState::Closed } })
            expectHourly(row.mText, row.mFrom, row.mAtNineteenSeven);
    }

    /// **A local something outside the script writes leaves its gate undecided.** A gate door
    /// opened by a lever's `set gate_door.open to 1` stands by the door's history, which the run's
    /// nought is not; the same door with no lever is decided, closed. Found in any spelling the
    /// compiler takes: a quoted id, a comment after it, spaces around the dot — and not where the
    /// text only names the local or sets a local of its own.
    TEST_F(VisibilityGatesTest, aLocalSomethingOutsideWritesLeavesTheGateUndecided)
    {
        static constexpr std::string_view door
            = "begin door_state\nshort open\nif ( open == 1 )\nenable\nelse\ndisable\nendif\nend door_state\n";

        struct Row
        {
            std::string_view mLever;
            GateState mState;
        };
        for (const Row& row : {
                 Row{ "begin lever\nset gate_door.open to 1\nend lever\n", GateState::Undecided },
                 Row{ "begin lever\nset \"Gate_Door\" . OPEN to 1 ; opened\nend lever\n", GateState::Undecided },
                 Row{ "begin lever\nshort open\nset open to 1\nmessagebox \"gate_door.open\"\nend lever\n",
                     GateState::Closed },
                 Row{ "begin lever\nset other_door.open to 1\nend lever\n", GateState::Closed },
             })
        {
            MWWorld::ESMStore store;
            for (const auto& [id, text] : { std::pair{ "door_state", door }, std::pair{ "lever", row.mLever } })
            {
                ESM::Script record;
                record.mId = ESM::RefId::stringRefId(id);
                record.mScriptText = std::string(text);
                store.insertStatic(record);
            }
            ESM::Activator gateDoor;
            gateDoor.mId = ESM::RefId::stringRefId("gate_door");
            gateDoor.mScript = ESM::RefId::stringRefId("door_state");
            store.insertStatic(gateDoor);
            store.setUp();

            Kept scripts(*this, store);
            MWScript::VisibilityGates gates;
            gates.build(store, scripts);
            ASSERT_EQ(gates.getGateCount(), 1u) << row.mLever;

            std::vector<MWScript::GateChange> changes;
            gates.update(mReads, changes);
            ASSERT_EQ(changes.size(), 1u);
            EXPECT_EQ(changes[0].mState, row.mState) << row.mLever;
        }

        const Compiled compiled = compile(door);
        const std::vector<MWScript::VisibilityLocal> open{ MWScript::VisibilityLocal{ .mType = 's', .mIndex = 0 } };
        std::vector<MWScript::VisibilityInput> inputs;
        EXPECT_EQ(mRun.run(scriptOf(compiled, open), mReads, inputs, mNamed), GateState::Undecided);
        EXPECT_EQ(mRun.run(scriptOf(compiled), mReads, inputs, mNamed), GateState::Closed)
            << "the same run with nothing written outside";
    }

    /// The gates of one evening script worn by a lantern, built and run from `from` to 19.7, then
    /// across the hour.
    void VisibilityGatesTest::expectHourly(std::string_view text, float from, GateState atNineteenSeven)
    {
        MWWorld::ESMStore store;
        ESM::Script evening;
        evening.mId = ESM::RefId::stringRefId("evening");
        evening.mScriptText = std::string(text);
        store.insertStatic(evening);
        ESM::Activator lantern;
        lantern.mId = ESM::RefId::stringRefId("lantern");
        lantern.mScript = evening.mId;
        store.insertStatic(lantern);
        store.setUp();

        Kept scripts(*this, store);
        MWScript::VisibilityGates gates;
        gates.build(store, scripts);
        ASSERT_EQ(gates.getGateCount(), 1u);

        std::vector<MWScript::GateChange> changes;
        const auto at = [&](float hour) {
            changes.clear();
            mReads.mFloats["gamehour"] = hour;
            gates.update(mReads, changes);
            return changes;
        };

        ASSERT_EQ(at(from).size(), 1u) << text;
        EXPECT_EQ(changes[0].mState, GateState::Closed);
        const std::vector<MWScript::GateChange> crossed = at(19.7f);
        if (atNineteenSeven == GateState::Closed)
            EXPECT_TRUE(crossed.empty()) << text;
        else
        {
            ASSERT_EQ(crossed.size(), 1u) << text;
            EXPECT_EQ(crossed[0].mState, atNineteenSeven);
        }
        EXPECT_TRUE(at(19.9f).empty()) << text;
        if (atNineteenSeven == GateState::Closed)
        {
            ASSERT_EQ(at(20.1f).size(), 1u) << "the hour turned: " << text;
            EXPECT_EQ(changes[0].mState, GateState::Open);
        }
        else
            EXPECT_TRUE(at(20.1f).empty()) << text;
        EXPECT_TRUE(at(20.6f).empty()) << text;
    }
}
