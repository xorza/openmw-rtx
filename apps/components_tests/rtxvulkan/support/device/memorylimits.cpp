#include "memorylimits.hpp"

#include <optional>
#include <stdexcept>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/memory/contentarena.hpp>
#include <components/rtxvulkan/device/memory/memory.hpp>
#include <components/rtxvulkan/device/memory/memorybudget.hpp>

namespace Rtx::Testing
{
    BudgetLimit::BudgetLimit(MemoryBudget& budget, const VkDeviceSize bytes)
        : mBudget(budget)
    {
        mBudget.limit(bytes);
    }

    BudgetLimit::~BudgetLimit()
    {
        mBudget.limit(std::nullopt);
    }

    VkDeviceSize budgetForCap(const Device& device, const VkDeviceSize cap)
    {
        if (!device.getMemory().hasBudget())
            throw std::runtime_error("a device with no budget extension cannot say what the heap holds");
        MemoryBudget& memory = device.getBudget();

        // The cap is the budget less what stands outside the arena and what that owes, which no budget moves: read
        // under the driver's own budget, where the cap stands above nought, it says what a budget for `cap` is.
        memory.limit(std::nullopt);
        const VkDeviceSize budget = memory.getVideoBudget().mBudget;
        const VkDeviceSize under = memory.contentCap(SlotLayout{}.mChunkBytes);
        if (under == 0)
            throw std::runtime_error("the device's own budget leaves the arena nothing, so no budget names a cap");
        return cap + (budget - under);
    }
}
