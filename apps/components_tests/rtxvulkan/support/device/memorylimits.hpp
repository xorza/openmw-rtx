#pragma once

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/memory/memorybudget.hpp>

namespace Rtx::Testing
{
    /// What `MemoryBudget::limit` is set to for as long as one stands, and taken off
    /// after: the device is the binary's, and a limit left behind is every later test's.
    class BudgetLimit
    {
    public:
        BudgetLimit(MemoryBudget& budget, VkDeviceSize bytes);
        ~BudgetLimit();

        BudgetLimit(const BudgetLimit&) = delete;
        BudgetLimit& operator=(const BudgetLimit&) = delete;

    private:
        MemoryBudget& mBudget;
    };

    /// The budget at which the content arena's cap stands at `cap` (`MemoryBudget::contentCap`), as the device holds
    /// what it holds now. Throws on a device with no budget extension, which cannot say what the heap holds.
    VkDeviceSize budgetForCap(const Device& device, VkDeviceSize cap);
}
