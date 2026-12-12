#include "InputHelper/ProcessingControl.h"
#include "InputHelper/OutputStage.h"
#include <atomic>
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

static void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

int main(int argc, char** argv)
{
    try {
        require(argc == 2, "Expected CTest workspace");
        // Cancel before the first writer exists; requests remain latched.
        ProcessingControl early;
        early.cancel();
        early.pause();
        early.resume();
        bool stopped = false;
        try { early.checkpoint(); }
        catch (const ProcessingCancelled&) { stopped = true; }
        require(stopped && early.cancelled(), "Early cancellation was lost");

        // A paused worker cannot advance until explicitly resumed.
        ProcessingControl paused;
        paused.pause();
        std::promise<void> entering;
        auto entered = entering.get_future();
        auto resumed = std::async(std::launch::async, [&] {
            ProcessingControl::Scope scope(paused);
            entering.set_value();
            ProcessingControl::check_current();
            return true;
        });
        entered.wait();
        const bool was_blocked = resumed.wait_for(50ms) == std::future_status::timeout;
        paused.resume();
        if (resumed.wait_for(2s) != std::future_status::ready)
            paused.cancel();
        require(resumed.get() && was_blocked, "Pause/resume checkpoint failed");

        // A paused worker must wake on cancellation, without a resume race.
        ProcessingControl cancelled;
        cancelled.pause();
        std::promise<void> entering_cancel;
        auto entered_cancel = entering_cancel.get_future();
        auto cancelled_worker = std::async(std::launch::async, [&] {
            ProcessingControl::Scope scope(cancelled);
            entering_cancel.set_value();
            try { ProcessingControl::check_current(); }
            catch (const ProcessingCancelled&) { return true; }
            return false;
        });
        entered_cancel.wait();
        cancelled.cancel();
        require(cancelled_worker.get(), "Cancel did not stop paused worker");

        // Nested synchronous helpers see the same session. A new session
        // and another thread are independent of a cancelled session.
        {
            ProcessingControl::Scope outer(cancelled);
            ProcessingControl fresh;
            {
                ProcessingControl::Scope inner(fresh);
                ProcessingControl::check_current();
            }
            bool restored = false;
            try { ProcessingControl::check_current(); }
            catch (const ProcessingCancelled&) { restored = true; }
            require(restored, "Nested scope failed to restore session");
            auto isolated = std::async(std::launch::async, [] {
                ProcessingControl::check_current();
                return true;
            });
            require(isolated.get(), "Session leaked into another thread");
        }
        ProcessingControl::check_current(); // no active scope after unwind

        // Cancel after data is written but before publication; the staged
        // output is cleaned and no subsequent queued item starts.
        OutputStage workspace(fs::absolute(argv[1]));
        const auto destination = workspace.root();
        ProcessingControl batch;
        std::promise<void> staged;
        auto staged_ready = staged.get_future();
        std::promise<void> proceed;
        auto proceed_ready = proceed.get_future();
        std::atomic<unsigned> started{0};
        auto worker = std::async(std::launch::async, [&] {
            for (unsigned i = 0; i < 2 && !batch.cancelled(); ++i) {
                ProcessingControl::Scope scope(batch);
                try {
                    ProcessingControl::check_current();
                    ++started;
                    OutputStage stage(destination);
                    auto path = stage.root() / "game.iso";
                    std::ofstream out(path, std::ios::binary);
                    out << "completed payload";
                    out.close();
                    require(!out.fail(), "Fixture write failed");
                    staged.set_value();
                    proceed_ready.wait();
                    ProcessingControl::check_current();
                    stage.publish({path});
                } catch (const ProcessingCancelled&) {
                    return true;
                }
            }
            return false;
        });
        if (staged_ready.wait_for(2s) != std::future_status::ready) {
            batch.cancel();
            proceed.set_value();
            worker.get();
            throw std::runtime_error("Worker did not reach publication gate");
        }
        batch.cancel();
        proceed.set_value();
        require(worker.get() && started == 1, "Cancellation started another queue entry");
        require(fs::is_empty(destination), "Cancelled stage was published or leaked");

        // Retrying with a new batch is permitted, not permanently cancelled.
        ProcessingControl retry;
        ProcessingControl::Scope retry_scope(retry);
        OutputStage stage(destination);
        const auto path = stage.root() / "game.iso";
        std::ofstream out(path, std::ios::binary);
        out << "retry";
        out.close();
        ProcessingControl::check_current();
        stage.publish({path});
        require(fs::is_regular_file(destination / "game.iso"), "Retry failed");
        std::cout << "PASS: processing control, pause/resume, cancellation and publication gate\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
