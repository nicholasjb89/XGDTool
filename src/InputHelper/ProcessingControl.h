#pragma once

#include <condition_variable>
#include <mutex>
#include <stdexcept>

// One instance per batch. Only the coordinator thread owns conversion
// objects; UI commands change this state, never writer/extractor pointers.
class ProcessingCancelled : public std::runtime_error {
public:
    ProcessingCancelled() : std::runtime_error("Processing cancelled") {}
};

class ProcessingControl {
public:
    void pause() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!cancelled_)
            paused_ = true;
    }

    void resume() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            paused_ = false;
        }
        changed_.notify_all();
    }

    void cancel() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cancelled_ = true;
            paused_ = false;
        }
        changed_.notify_all();
    }

    bool cancelled() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return cancelled_;
    }

    void checkpoint() {
        std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait(lock, [this] { return cancelled_ || !paused_; });
        if (cancelled_)
            throw ProcessingCancelled();
    }

    // Bind the batch only on the coordinator's thread. Existing synchronous
    // readers/writers can check it without propagating UI concerns through
    // every constructor. Compression pool threads are not bound and must
    // finish their submitted work normally before their owners unwind.
    class Scope {
    public:
        explicit Scope(ProcessingControl& control) : previous_(active_) {
            active_ = &control;
        }
        ~Scope() { active_ = previous_; }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    private:
        ProcessingControl* previous_;
    };

    static void check_current() {
        if (active_)
            active_->checkpoint();
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    bool paused_{false};
    bool cancelled_{false};
    inline static thread_local ProcessingControl* active_{nullptr};
};
