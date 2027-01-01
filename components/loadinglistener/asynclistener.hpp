#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include <components/common/locking/mutex.hpp>

#include "loadinglistener.hpp"

namespace Loading {
/// Keeps what one thread reports until another shows it, which may have no screen for it yet.
class AsyncListener : public Listener {
public:
    void setLabel(std::string_view label, bool important) override;
    void setStages(const std::vector<Stage>& stages) override;
    void startStage() override;
    void setItems(std::size_t count, ItemBar bar) override;
    void startItem(std::string_view name, std::size_t range) override;
    void setProgressRange(std::size_t range) override;
    void setProgress(std::size_t value) override;

    void increaseProgress(std::size_t increase) override { /* not implemented */ }

    /// Tells `listener` what was reported since the last call.
    void update(Listener& listener);

private:
    void addCall(std::function<void(Listener&)>&& call);
    void addRangeStart(std::function<void(Listener&)>&& call);

    Mutex mMutex{ "async listener" };
    std::vector<std::function<void(Listener&)>> mCalls;
    std::optional<std::size_t> mProgressUpdate;
};
} // namespace Loading
