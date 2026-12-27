#pragma once

#include <osg/Referenced>
#include <osg/ref_ptr>

#include <components/resource/imageheader.hpp>
#include <components/vfs/pathutil.hpp>

#include "vfsstamps.hpp"

namespace Rtx
{
    class ImageDerivation;
}

namespace MWRender
{
    class KeptSources;

    /// **The renderer's headers, from a file's record where its stamp stands, and derived where a loader reads it
    /// otherwise** (`Resource::HeaderDeriver`): the records the session keeps (`KeptSources`), what a read comes to by
    /// `Rtx::ImageDerivation`, and each derivation filed as it is made. Asked from every loader's thread at once.
    class HeaderSources final : public Resource::HeaderDeriver
    {
    public:
        /// @param kept the session's records, which outlive this, or null for none: every header derived where its
        ///        file is read.
        HeaderSources(const VFS::Manager& vfs, Rtx::ImageDerivation& derivation, KeptSources* kept);

        HeaderSources(const HeaderSources&) = delete;
        HeaderSources& operator=(const HeaderSources&) = delete;
        ~HeaderSources() override = default;

        Resource::HeaderLookup find(VFS::Path::NormalizedView path) override;

        osg::ref_ptr<const osg::Referenced> derive(const Read& read) override;

    private:
        VfsStamps mStamps;
        Rtx::ImageDerivation& mDerivation;
        KeptSources* const mKept;
    };
}
