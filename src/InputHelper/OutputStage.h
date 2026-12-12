#pragma once

#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>
#include <set>
#include <iostream>

// A private, same-filesystem workspace. Only explicitly finalized outputs
// may leave it. Never reuse or delete a workspace belonging to another run.
class OutputStage {
public:
    explicit OutputStage(const std::filesystem::path& parent)
    {
        namespace fs = std::filesystem;
        fs::create_directories(parent);
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned i = 0; i < 100; ++i) {
            auto candidate = parent / (".xgd-stage-" + std::to_string(stamp) + "-" + std::to_string(i));
            if (fs::create_directory(candidate)) {
                root_ = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error("Could not create private conversion staging directory");
    }

    ~OutputStage() noexcept
    {
        std::error_code ec;
        std::filesystem::remove_all(root_, ec);
        if (ec) {
            try {
                std::cerr << "Warning: could not clean staging directory: "
                          << root_ << ": " << ec.message() << '\n';
            } catch (...) {}
        }
    }
    OutputStage(const OutputStage&) = delete;
    OutputStage& operator=(const OutputStage&) = delete;

    const std::filesystem::path& root() const { return root_; }

    // All writers return immediate children of the workspace (a GoD tree or
    // a set of split files). Reject missing, unexpected or duplicate outputs.
    std::vector<std::filesystem::path> destinations(
        const std::vector<std::filesystem::path>& outputs) const
    {
        namespace fs = std::filesystem;
        if (outputs.empty())
            throw std::runtime_error("Writer produced no outputs");
        std::set<fs::path> seen;
        std::vector<fs::path> result;
        for (const auto& path : outputs) {
            if (path.parent_path() != root_ || !seen.insert(path).second)
                throw std::runtime_error("Invalid staged output path");
            const auto status = fs::symlink_status(path);
            if (!fs::is_regular_file(status) && !fs::is_directory(status))
                throw std::runtime_error("Staged output missing or invalid: " + path.string());
            result.push_back(root_.parent_path() / path.filename());
        }
        for (const auto& entry : fs::directory_iterator(root_))
            if (!seen.count(entry.path()))
                throw std::runtime_error("Unexpected staged output: " + entry.path().string());
        return result;
    }

    // Single outputs publish with a same-filesystem rename. Multi-file sets
    // roll back already published members on a controlled publication failure.
    // This is sequential preflight protection, not a concurrent writer lock
    // or a power-loss-atomic transaction across several files.
    std::vector<std::filesystem::path> publish(
        const std::vector<std::filesystem::path>& outputs)
    {
        namespace fs = std::filesystem;
        auto result = destinations(outputs);
        for (const auto& path : result)
            if (fs::exists(fs::symlink_status(path)))
                throw std::runtime_error("Destination appeared during conversion: " + path.string());
        size_t moved = 0;
        try {
            for (; moved < outputs.size(); ++moved) {
                if (fs::exists(fs::symlink_status(result[moved])))
                    throw std::runtime_error("Destination appeared during publication: " + result[moved].string());
                fs::rename(outputs[moved], result[moved]);
            }
        } catch (...) {
            bool rollback_failed = false;
            while (moved > 0) {
                --moved;
                std::error_code ec;
                fs::rename(result[moved], outputs[moved], ec);
                rollback_failed |= static_cast<bool>(ec);
            }
            if (rollback_failed)
                throw std::runtime_error("Output publication and rollback failed; inspect destination for partial set");
            throw;
        }
        return result;
    }

private:
    std::filesystem::path root_;
};
