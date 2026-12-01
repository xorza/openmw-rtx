#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <stop_token>
#include <utility>

#include <components/platform/thread.hpp>

namespace Misc
{
    /// The lock between a frame and the workers it keeps, and the two waits across it — the dance and not
    /// the data, which stays with its owner. Every operation is a template on what it runs, so nothing here
    /// allocates on the frame's path. A worker that throws ends the process: `std::terminate` is called where
    /// it was thrown, and the crash catcher's report names the exception beside that thread's stack. A
    /// worker's failure is a bug; what the world supplies a worker refuses in its own results.
    class Monitor
    {
    public:
        Monitor() = default;

        /// How a wait with a patience ended (`awaitFor`).
        enum class Awaited : std::uint8_t
        {
            Ready,

            /// No worker can make it ready, as `await` answers false.
            Hopeless,

            /// The patience passed with a worker still at it.
            StillWaiting,
        };

        /// Runs `write` under the lock and wakes nobody, answering with whatever it answered — by
        /// value, so a caller cannot hand back a reference into state the lock guarded.
        template <class Write>
        auto under(Write write)
        {
            const std::scoped_lock lock(mMutex);
            return write();
        }

        /// The frame's side: runs `write` under the lock, which answers whether it gave a worker anything,
        /// and wakes one worker if it did and not all, because what a `give` adds is one piece of work. A
        /// caller that adds several calls this several times, which is what wakes several. **The work and
        /// the worker's waking are published in one lock hold**: a worker given work is not idle until it
        /// has looked at it, and an `await` that read the work queued while the flag still said idle would
        /// answer that no worker can make it ready
        /// (https://en.cppreference.com/w/cpp/thread/condition_variable).
        ///
        /// @return what `write` answered: whether it gave work.
        template <class Write>
        bool give(Write write)
        {
            const bool given = under([&] {
                const bool gave = write();
                if (gave)
                    mIdle = false;
                return gave;
            });
            if (given)
                mToWorker.notify_one();
            return given;
        }

        /// A worker's side: runs `write` under the lock, then wakes the frame.
        template <class Write>
        void hand(Write write)
        {
            under(std::move(write));
            mToFrame.notify_all();
        }

        /// The frame's side: waits until `ready`, or until no worker can make it so — none in a turn,
        /// and the last to look found nothing given, or none serving at all — and says which. A wait
        /// for what nothing will hand over ends rather than waiting for ever.
        template <class Ready>
        bool await(Ready ready)
        {
            std::unique_lock<std::mutex> lock(mMutex);
            mToFrame.wait(lock, [&] { return ready() || (mIdle && mBusy == 0); });
            return ready();
        }

        /// `await` for `patience` at most: for a frame that waits on its workers under a screen it must keep drawing.
        template <class Ready>
        Awaited awaitFor(const std::chrono::milliseconds patience, Ready ready)
        {
            std::unique_lock<std::mutex> lock(mMutex);
            if (!mToFrame.wait_for(lock, patience, [&] { return ready() || (mIdle && mBusy == 0); }))
                return Awaited::StillWaiting;
            return ready() ? Awaited::Ready : Awaited::Hopeless;
        }

        /// A worker's whole loop: wait for work, pick it up, do it, and again until stopped. `ready` and
        /// `take` share one lock hold, or a second worker would empty the queue between them; `turn` runs
        /// with the lock released, or a bake would put the workers in single file. A stop is answered before
        /// anything is picked up.
        ///
        /// @param ready whether there is anything to do. Under the lock.
        /// @param take what to pick up. Under the same lock hold, so nothing can take it first.
        /// @param turn what to do about it, handed the stop token so a long turn can give up part way.
        ///        Outside the lock, and it reaches this monitor again for what it hands back.
        template <class Ready, class Take, class Turn>
        void serve(const std::stop_token& stop, Ready ready, Take take, Turn turn)
        {
            serve(stop, std::move(ready), std::move(take), std::move(turn), [] {});
        }

        /// `serve` for a worker that keeps something between its turns: `idle` runs after a turn that left nothing
        /// ready, outside the lock and before the worker waits, **still counted in its turn**, so what it lets go of
        /// there is gone by the time a frame is told no worker is busy (`await`).
        template <class Ready, class Take, class Turn, class Idle>
        void serve(const std::stop_token& stop, Ready ready, Take take, Turn turn, Idle idle)
        {
            // Under the lock, or the wake could land between a worker's check and its wait.
            const std::stop_callback woken(stop, [this] {
                const std::scoped_lock lock(mMutex);
                mToWorker.notify_all();
            });

            bool busy = false;
            for (;;)
            {
                {
                    std::unique_lock<std::mutex> lock(mMutex);
                    if (busy)
                    {
                        if (!stop.stop_requested() && !ready())
                        {
                            lock.unlock();
                            idle();
                            lock.lock();
                        }
                        busy = false;
                        if (--mBusy == 0)
                            mToFrame.notify_all();
                    }

                    mToWorker.wait(lock, [&] {
                        if (stop.stop_requested() || ready())
                            return true;

                        // Idle is said under the lock it is read under, and once per wait.
                        if (!mIdle)
                        {
                            mIdle = true;
                            mToFrame.notify_all();
                        }
                        return false;
                    });

                    if (stop.stop_requested())
                    {
                        mIdle = true;
                        mToFrame.notify_all();
                        return;
                    }

                    ++mBusy;
                    busy = true;
                    take();
                }

                turn(stop);
            }
        }

    private:
        std::mutex mMutex;

        std::condition_variable mToWorker;
        std::condition_variable mToFrame;

        /// Whether the last worker to look found nothing ready since the last `give`, and how many are
        /// in a turn: no worker can hand anything over where the first holds and none is busy. Until
        /// a worker serves, none can.
        bool mIdle = true;
        std::int32_t mBusy = 0;
    };
}
