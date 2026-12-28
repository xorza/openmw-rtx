#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/renderer/guirenderer.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/frameslots.hpp>
#include <components/rtxvulkan/device/queue/growablebuffer.hpp>

#include "guipass.hpp"
#include "guitextures.hpp"

namespace Rtx
{
    class Device;
    class Image;
    class Presenter;

    /// The interface over the frame: its pass, the textures it samples, and a ring of its own beside
    /// the frame's. Taken after the frame is submitted, recorded into the present's submit or one of
    /// its own, and waited for by nobody but the draw two behind it, because a menu is drawn on
    /// frames with no world and the frame has nothing to gain by being held open for it.
    class GuiDrawer
    {
    public:
        explicit GuiDrawer(const Device& device);

        /// Draws into images made in `format` from here on, which it makes its pipelines for: before the first draw,
        /// and again where the target is made in another format, with no draw in flight.
        void drawInto(VkFormat format);

        GuiTextures& getTextures() { return mTextures; }
        const GuiTextures& getTextures() const { return mTextures; }

        /// Takes `batches` of `vertices` for the next draw, replacing a draw taken and never
        /// recorded: a frame that was not shown.
        void prepare(std::span<const GuiVertex> vertices, std::span<const GuiBatch> batches);

        /// Whether a draw was taken and not yet recorded.
        bool isPrepared() const { return mPrepared; }

        /// Draws what was taken into `shown` and shows it through `presenter`: recorded into the present's own
        /// submit, ahead of its blit, which saves a second head barrier and queue trip every frame. **Into a submit of
        /// its own where the presenter takes no image**, a window minimised, a surface stale through a resize, an
        /// acquire that gave nothing or a surface lost: `prepare` deferred the draw's vertices for this submit, and
        /// a frame with no world makes no other (`docs/architecture.md`, "The interface is drawn in the present's
        /// submit, and in one of its own where the present takes no image").
        void present(Presenter& presenter, const Image& picture, const Image& shown);

        /// The draw taken, into a submit of its own and not waited for, where nothing presents.
        void submit(const Image& picture, const Image& shown);

    private:
        /// Records the draw taken into `commands`: `picture` into `shown` whole, and the batches
        /// over it. Both are taken from `PresentTarget::sResting`, `shown` rewritten whole; `picture`
        /// is left there and `shown` in `shownAfter`, the use what comes next reads it in.
        void record(VkCommandBuffer commands, const Image& picture, const Image& shown, const ImageUse& shownAfter);

        /// What one draw records into and draws out of. The vertices carry the submit that bound
        /// them, which is what says the slot is free again.
        struct Slot
        {
            LentCommands mCommands;

            /// Rewritten every draw and grown to the busiest one so far, staged as every host write is
            /// (`Uploads`).
            GrowableBuffer mVertices;
        };

        const Device& mDevice;

        /// What `drawInto` was last told, and the pass made for it.
        VkFormat mFormat = VK_FORMAT_UNDEFINED;
        std::optional<GuiPass> mPass;
        GuiTextures mTextures;

        /// The batches, resolved from slots to what the pass wants. Kept so that a draw allocates
        /// nothing.
        std::vector<GuiDraw> mDraws;

        PerSlot<Slot> mSlots;

        /// How many draws were prepared, which picks the slot: the next on every prepare, drawn or not, so a slot
        /// waits on its use two prepares ago. A count of draws recorded held the slot after a prepare no present
        /// showed, and the next prepare then waited on the write it had itself deferred, a device frame a frame
        /// through a resize drag.
        std::uint64_t mPrepares = 0;

        /// The slot the prepared draw is recorded from.
        FrameSlot mSlot{ 0 };

        bool mPrepared = false;
    };
}
