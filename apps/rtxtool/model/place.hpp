#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <osg/Vec3f>

#include <components/misc/worldposition.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/rtx/world/weather.hpp>

namespace RtxTool
{
    class BlockFile;
    struct BlockField;

    struct Approach;

    /// A cell as Morrowind addresses one, read once from its spelling: a pair of integers is an exterior, anything
    /// else is an interior's name. The spelling and not an id, because the world's `findExteriorPosition` and
    /// `findInteriorPosition` turn one into the other, as for a player typing `coc`. One rule for whoever asks:
    /// `coc` would find an exterior by its name too, which nothing outside a loaded world can tell from an
    /// interior's, so a film planning its cuts before the world loads and the stager read the same cell.
    class CellAddress
    {
    public:
        /// No cell, which stays wherever the game already is.
        CellAddress() = default;

        /// `spelling` as `--cell` and a view's `cell` take it. An exterior is spelt again as `x,y`:
        /// the pair may have spaces around its integers, which the world does not read.
        explicit CellAddress(std::string_view spelling);

        static CellAddress exterior(std::int32_t gridX, std::int32_t gridY);

        /// An interior by its name, where the cell itself says it is one, whatever the name spells.
        static CellAddress interior(std::string_view name);

        bool empty() const { return mSpelling.empty(); }

        bool isExterior() const { return mExterior; }

        /// The pair `x,y` out of doors and the name indoors: what `--cell` takes and a view says.
        const std::string& getSpelling() const { return mSpelling; }

        bool operator==(const CellAddress&) const = default;

    private:
        std::string mSpelling;
        bool mExterior = false;
    };

    /// Where a stop stands: a cell, and where the eye is inside it.
    struct Stand
    {
        /// The cell to teleport to.
        CellAddress mCell{};

        /// Where the eye goes and what it looks at, in the world. Both left out leaves the player where the cell
        /// put them and their own camera alone.
        ///
        /// **In doubles, as every place this tool holds is**: a float steps by a sixteenth of a unit a hundred
        /// cells out, and an eye flown along one stepped with it, which a film read as the renderer's
        /// (`docs/research/2026-12-05-a-far-land-on-a-float-grid.md`). A facing and a direction have no place,
        /// and stay floats.
        std::optional<Misc::WorldPosition> mEye{};
        std::optional<Misc::WorldPosition> mLook{};

        /// Whether the place's lamps light it. False where a view says `lamps = false`, which hides
        /// them through the seam's view mask as the game's own `Mask_Lighting` does, so a place lit
        /// by what glows in it can be judged by that light alone.
        bool mLamps = true;

        /// The weapon the player holds drawn, by its id as the content files spell it, seen through
        /// the player's own first-person eye, which stands at `mEye`. Empty where a view says no
        /// `arms`: the eye is a camera of its own, and the body is hidden from it.
        std::string mArms{};

        /// The point the eye faces: `mLook`, or due north where it names nothing or the eye itself,
        /// because a direction of no length aims nothing. One answer, because `CameraDriver`
        /// aims at it and `Check::CameraStands` asserts the camera reached it. Only for a stand that
        /// names an eye.
        Misc::WorldPosition getLook() const;

        /// Faces the eye at `look`, and answers whether there was an eye to face: a stand with none
        /// puts the player where the cell puts one, facing where it faces them, so a look over it
        /// would be dropped without a word.
        bool lookAt(const Misc::WorldPosition& look);

        /// The same facing as the game's own rotation of a body, in radians: `(pitch, 0, yaw)` in the order
        /// `ESM::Position::rot` keeps them, yaw clockwise from north and pitch negative looking up, which
        /// `MWRender::Camera` negates into its own angles. The one derivation of a facing, so a body stood by a
        /// stand and the bearing a stand prints cannot disagree.
        osg::Vec3f getRotation() const;

        /// The unit vector a body with `rotation` faces, which is `getRotation`'s inverse: a stand
        /// read back off a body the harness rotated by a stand is that stand.
        static osg::Vec3f forwardOf(const osg::Vec3f& rotation);

        /// The unit vector along the level of the yaw: the way a player facing like this stand walks.
        osg::Vec3f getLevelAhead() const;

        /// A flight into this stand from `left` units to its left and `behind` units behind it, facing its look all
        /// the way, arriving at the last of `frames` frames of `step` seconds through a world held still: what
        /// `noise --strafe` and `--walk` take a frame at the end of. Both along the level of the yaw, as a player
        /// walks; a negative `behind` starts in front of the stand and walks back. Only for a stand that names an
        /// eye, and for two frames or more.
        Approach approachFrom(float left, float behind, float step, std::uint32_t frames) const;
    };

    /// Where a stop flies to, and how fast. A route is what puts a cell arriving into a
    /// measurement at all. The view file states the first three or none, `loadViews`.
    struct Route
    {
        /// Where the eye ends and what it looks at there.
        Misc::WorldPosition mTo;
        Misc::WorldPosition mLookTo{};

        /// World units a second, more than nought. A Morrowind exterior cell is 8,192 across.
        float mSpeed = 0.0f;

        /// Whether the world stays as the stop holds it while the eye flies: a flight a command stages into a place
        /// a still reference stands at (`Stand::approachFrom`). False for a view's route, which walks through a
        /// living world (`VerbPolicy::mFliesRoutes`).
        bool mWorldHeld = false;
    };

    /// Where a flight into a stand leaves from, and the route it flies: `Stand::approachFrom`.
    struct Approach
    {
        Stand mFrom;
        Route mRoute;
    };

    /// The sky a place is seen under, asked of the game's own weather system rather than derived. Named for the
    /// place, because `Sky` is a namespace `Rtx` names.
    struct PlaceSky
    {
        std::optional<float> mHour{};

        /// Which day of Morrowind's calendar, counted from the one a new game begins on. Only the
        /// moons read it: a phase runs on a three-day cycle and no hour can stand for a date.
        std::optional<std::int32_t> mDay{};

        /// A weather, read once off a name by the parsers and named again only where text is
        /// printed. Set immediately, so a stop stands under it from its first frame.
        std::optional<Rtx::Weather> mWeather{};

        /// Where the air's clocks stand at a stop's first counted frame, or nothing to leave them wherever the
        /// session's frames carried them: the fog drifts and churns on these, so without it a place is drawn under
        /// the air of however many frames the run had drawn. Held until that frame and free after it
        /// (`MWRender::RtxRun::getHeldAir`).
        std::optional<Rtx::AirClock> mAir{};
    };

    /// **Where, and under what sky**: what a view states, a film's key stands at, a finding was met at and a window
    /// was left at. A stop is a place with how long it runs and what it writes (`Stop`), and only a stop carries
    /// those.
    struct Place
    {
        /// What the report and the hashes call it. A view id where the run came from a view file.
        std::string mName{};

        /// What the report prints beside the name.
        std::string mNote{};

        Stand mStand{};
        PlaceSky mSky{};
    };

    /// `place` with nothing in it that a frame says of where a run stands, its eye, its look and its sky, and all the
    /// rest: what a note of a run begins from (`StandingNote`), whose eye before a frame stood would be a place no
    /// frame was at.
    Place unstood(Place place);

    /// Reads `field` of `file` into `place` where it is one of the fields every place states — `cell`,
    /// `pos`, `look`, `note`, `hour`, `weather`, `air`, `lamps` and `arms` — and says whether it
    /// was: what a view and a film's key have in common.
    bool readPlace(const BlockFile& file, const BlockField& field, Place& place);
}
