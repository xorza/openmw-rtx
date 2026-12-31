#pragma once

#include <components/common/containers/rowindex.hpp>

namespace Rtx {
/// One texture the GUI draws from, or nothing. Nothing is a state and not an index, because a
/// MyGUI texture exists before it is given one: `createManual` is what takes the slot, and
/// everything before that has to answer.
using GuiSlot = RowIndex<struct GuiRows>;
} // namespace Rtx
