#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <glm/vec3.hpp>

#include <apps/openmw/mwmechanics/pathfinding.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <apps/rtxtool/model/walk.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/refnum.hpp>

namespace RtxTool {
/// How a path was found, as a title and a record say it.
std::string_view nameOf(MWMechanics::PathOrigin origin);

/// The actor of `number`, or an empty pointer where it is gone.
MWWorld::Ptr actorOf(ESM::RefNum number);

glm::vec3 placeOf(const MWWorld::Ptr& actor);

/// The path `actor` walks, or null where it walks none.
const MWMechanics::PathFinder* pathOf(const MWWorld::Ptr& actor);

/// An ordinary creature of the content, stood somewhere and told to travel, so the path it takes is the game's own.
/// Of one mind: it neither greets, fights nor flees, and only the ground turns it aside.
///
/// Known by its number and not held: the game may take it away. Whoever stood it takes it away with `remove`.
class Walker {
public:
    /// What came of a walk that ended.
    struct Ended {
        Walk mWalk;
        WalkEnd mEnd = WalkEnd::Walking;
        float mSeconds = 0.0f;

        /// How its path was found when last seen, or nothing where it asked for none.
        std::optional<MWMechanics::PathOrigin> mOrigin;
    };

    /// Stands one of `who` at `place`, in the player's worldspace.
    Walker(const ESM::RefId& who, const glm::vec3& place);

    ESM::RefNum getNumber() const { return mNumber; }

    /// The creature itself, or an empty pointer where it is gone.
    MWWorld::Ptr get() const { return actorOf(mNumber); }

    bool isWalking() const { return mGoing.has_value(); }

    /// Sends it to `walk.mTo`, from where it stands.
    void send(Walk walk);

    /// Watches its walk for `seconds` more, and gives it back once it ended. Only while it stands.
    std::optional<Ended> step(float seconds);

    void remove();

private:
    struct Going {
        Walk mWalk;
        WalkWatch mWatch;
        std::optional<MWMechanics::PathOrigin> mOrigin{};
    };

    ESM::RefNum mNumber;
    std::optional<Going> mGoing;
};

/// What came of a walk, in a line: `stuck after 12.3 s, over the mesh`.
std::string describeEnd(const Walker::Ended& ended);
} // namespace RtxTool
