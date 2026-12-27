#include "texelreads.hpp"

#include <components/resource/imageheader.hpp>

namespace Rtx
{
    TexelReads& TexelReads::operator+=(const TexelReads& other)
    {
        for (std::size_t at = 0; at < sTexelReadCount; ++at)
        {
            mCounts[at] += other.mCounts[at];
            mBytes[at] += other.mBytes[at];
        }
        mChainsFoundWhole += other.mChainsFoundWhole;
        mCancelled += other.mCancelled;
        return *this;
    }

    Result<osg::ref_ptr<const osg::Image>, Resource::TexelsUnread> readTexels(
        const osg::Image& image, const TexelRead why, TexelReads& reads)
    {
        Result<osg::ref_ptr<const osg::Image>, Resource::TexelsUnread> texels = Resource::texelsOf(image);
        if (!texels.isOk() || texels.value().get() == &image)
            return texels;
        ++reads.mCounts[static_cast<std::size_t>(why)];
        reads.mBytes[static_cast<std::size_t>(why)] += texels.value()->getTotalSizeInBytesIncludingMipmaps();
        return texels;
    }

    std::string_view describe(const Resource::TexelsUnread unread)
    {
        switch (unread)
        {
            case Resource::TexelsUnread::Unreadable:
                return "its file no longer reads";
            case Resource::TexelsUnread::NotTheHeaders:
                return "its file is no longer the one its header was read from";
        }
        return {};
    }
}
