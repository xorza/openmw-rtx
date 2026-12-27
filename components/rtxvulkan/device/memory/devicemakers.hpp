#pragma once

#include <components/rtxvulkan/device/lifetime/graveyard.hpp>

namespace Rtx
{
    class LogicalDevice;
    class MemoryAllocator;
    class Timeline;

    /// **What a resource is made with**: where its handles wait, and where its memory comes from. Two pointers, handed
    /// by value, so what keeps one can be moved.
    class DeviceMakers
    {
    public:
        DeviceMakers(Graveyard& graveyard, MemoryAllocator& memory)
            : mGraveyard(&graveyard)
            , mMemory(&memory)
        {
        }

        Graveyard& getGraveyard() const { return *mGraveyard; }
        MemoryAllocator& getMemory() const { return *mMemory; }
        const LogicalDevice& getDevice() const { return mGraveyard->getDevice(); }
        const Timeline& getTimeline() const { return mGraveyard->getTimeline(); }

    private:
        Graveyard* mGraveyard;
        MemoryAllocator* mMemory;
    };
}
