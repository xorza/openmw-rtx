#pragma once

#include <cstddef>
#include <span>
#include <vector>

#include <osg/Node>
#include <osg/StateSet>
#include <osg/ref_ptr>

#include <components/rtx/common/runs.hpp>
#include <components/rtx/mirror/materialresolver.hpp>

namespace Rtx
{
    /// **The materials a model wears, read on a thread that is not the frame's with none of its meshes**: one reading
    /// a chain of state sets, however many drawables stand under it, with what the frame keys it on
    /// (`TemplateWalk::readMaterials`). What stands a model's textures ahead of the cell that wears it
    /// (`MaterialsAhead`). The readings point into the template's own state sets, which this holds.
    struct ModelMaterials
    {
        osg::ref_ptr<const osg::Node> mTemplate;

        std::vector<MaterialReading> mReadings;

        /// Each reading's chain of the state sets that state anything, root first, into `mChains`
        /// (`MaterialResolver::chainOf`).
        std::vector<Run> mChainOf;
        std::vector<const osg::StateSet*> mChains;

        std::span<const osg::StateSet* const> chainOf(const std::size_t reading) const
        {
            return mChainOf[reading].in(std::span<const osg::StateSet* const>(mChains));
        }

        /// Empties it for the next model, keeping the room every list grew.
        void reuse()
        {
            mTemplate = nullptr;
            mReadings.clear();
            mChainOf.clear();
            mChains.clear();
        }
    };
}
