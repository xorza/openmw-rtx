#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include <volk.h>

#include <components/rtxvulkan/device/bringup/bindingtable.hpp>
#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/device/lifetime/owned.hpp>
#include <components/rtxvulkan/shaders/shared/sets.h>

namespace Rtx
{
    class Device;
    class NotFiniteCensus;

    // The pushed set first and the shared ones after it with no gap, because Vulkan wants a layout
    // at every number below the highest a pipeline names and a set a pass does not read has none.
    static_assert(Shaders::SET_PASS == 0, "the pass's own set is the first");

    /// The sets a pipeline reads beside its own pushed one, each named for what it holds. A layout
    /// and a bind put each at the number `shaders/sets.h` gives it, so no list's order has to agree
    /// with another's. Null is a set the pipeline does not read.
    template <class Handle>
    struct SharedSets
    {
        Handle mTextures{};
        Handle mChannels{};
        Handle mVolume{};

        /// Every set at its number, with null at `SET_PASS`, which is the pipeline's own.
        std::array<Handle, Shaders::SET_COUNT> byNumber() const
        {
            std::array<Handle, Shaders::SET_COUNT> sets{};
            sets[Shaders::SET_TEXTURES] = mTextures;
            sets[Shaders::SET_CHANNELS] = mChannels;
            sets[Shaders::SET_VOLUME] = mVolume;
            return sets;
        }
    };

    /// The bindings a pipeline's layout states, by set: each set's table, the census left out of
    /// `SET_PASS`'s, and null for a set the layout does not name.
    using SetTables = std::array<const BindingTable*, Shaders::SET_COUNT>;

    /// The layouts themselves and not their handles, so a pipeline layout keeps each set's bindings
    /// beside it and holds every module to them (`ShaderCode::stage`). Each outlives what is made
    /// with it.
    using SharedSetLayouts = SharedSets<const SetLayout*>;
    using SharedSetBinds = SharedSets<VkDescriptorSet>;

    /// A pass's own descriptor set layout and the pipeline layout that names it and the shared sets
    /// — one statement for compute, trace and graphics pipelines, which differ in nothing about how
    /// descriptors reach them. `SET_PASS` is always a push descriptor set: nothing in this renderer
    /// wants a descriptor pool on the frame path.
    ///
    /// **Borrowed by every pipeline made against it**, for the pipeline's own length: a pass owns its layouts
    /// ahead of its pipelines, and several of one push range and one set share one, so a set pushed or bound
    /// for one stands for the next (Vulkan's layout compatibility, the same layout the strongest form of it).
    /// Neither copied nor moved, since a pipeline holds it by reference.
    class PipelineLayout
    {
    public:
        /// Nothing passed outlives the call. `bindings` is `SET_PASS`; `push` is the one push range, whole
        /// at offset zero, where a size of nought declares none (Vulkan takes no empty range); `shared` is
        /// every other set the layout will ever be handed. **The census at `BIND_CENSUS`, where the device
        /// counts**, is added here so no pass declares it and pushed by `pushDescriptors` so no pass writes it.
        PipelineLayout(const Device& device, std::span<const VkDescriptorSetLayoutBinding> bindings,
            const VkPushConstantRange& push, const SharedSetLayouts& shared);

        PipelineLayout(const PipelineLayout&) = delete;
        PipelineLayout& operator=(const PipelineLayout&) = delete;
        ~PipelineLayout() = default;

        VkPipelineLayout getHandle() const { return mHandle.get(); }

        /// The range as declared, so a push is written with the stages the layout named and checked
        /// against the size it named.
        const VkPushConstantRange& getPushRange() const { return mPush; }

        /// How many sets the layout names, its own among them: the shared ones are the numbers
        /// between `SET_PASS` and this, which is what a bind has to hand over.
        std::uint32_t getSetCount() const { return mSetCount; }

        /// `SET_PASS`'s bindings as the pass declared them, the census's left out.
        const BindingTable& getBindings() const { return mOwn; }

        /// Every set's bindings as its layout was made from them, `getBindings` at `SET_PASS`, and
        /// null for a set the layout does not name. Valid while this lives.
        SetTables getSetTables() const;

        /// The census the set binds at `BIND_CENSUS`, or null where the device does not count.
        const NotFiniteCensus* getCensus() const { return mCensus; }

    private:
        BindingTable mOwn;

        /// The shared sets' bindings, copied, by number: nothing at `SET_PASS` and at a set the
        /// layout does not name.
        std::array<std::optional<BindingTable>, Shaders::SET_COUNT> mShared;

        const NotFiniteCensus* mCensus;
        SetLayout mSetLayout;
        Owned<VkPipelineLayout, vkDestroyPipelineLayout> mHandle;
        VkPushConstantRange mPush;
        std::uint32_t mSetCount = 0;
    };
}
