#include "InputHelper/OutputStage.h"
#include "SplitFStream/SplitFStream.h"
#include <fstream>
#include <iterator>
#include <iostream>

namespace fs = std::filesystem;

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}
std::string read_file(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
void write_file(const fs::path& path, const std::string& data)
{
    std::ofstream out(path, std::ios::binary);
    out << data;
    out.close();
    require(!out.fail(), "Fixture write failed");
}

int main(int argc, char** argv)
{
    try {
        require(argc == 2, "Expected CTest workspace");
        OutputStage workspace(fs::absolute(argv[1]));
        const auto parent = workspace.root();
        fs::path abandoned;
        // Simulate an exception unwinding an active writer, just as a
        // cancellation or read/write error unwinds it in the application.
        try {
            OutputStage stage(parent);
            abandoned = stage.root();
            split::ofstream out(stage.root() / "game.iso");
            out.write("partial", 7);
            throw std::runtime_error("synthetic interrupted write");
        } catch (const std::runtime_error& e) {
            require(std::string(e.what()) == "synthetic interrupted write", "Unexpected exception");
        }
        require(!fs::exists(abandoned) && !fs::exists(parent / "game.iso"),
                "Interrupted write escaped staging");

        // Destructor must not finalize a split stream, even without a stage.
        {
            split::ofstream out(parent / "unclosed.iso");
            out.write("partial", 7);
        }
        require(!fs::exists(parent / "unclosed.iso") && fs::exists(parent / "unclosed.1.iso"),
                "Destructor unexpectedly published final name");
        fs::remove(parent / "unclosed.1.iso");

        // Explicit close must propagate a rename failure and never overwrite.
        {
            OutputStage stage(parent);
            const auto target = stage.root() / "game.iso";
            split::ofstream out(target);
            out.write("new", 3);
            write_file(target, "sentinel");
            bool failed = false;
            try { out.close(); } catch (const std::exception&) { failed = true; }
            require(failed && read_file(target) == "sentinel", "Rename failure hidden or sentinel changed");
        }

        // Retry after failure; explicit close and publish report final paths.
        {
            OutputStage stage(parent);
            split::ofstream out(stage.root() / "game.iso");
            out.write("complete", 8);
            out.close();
            out.close(); // finalization is idempotent
            require(!fs::exists(parent / "game.iso"), "Published before transaction commit");
            const auto paths = stage.publish(out.paths());
            require(paths.size() == 1 && paths[0] == parent / "game.iso", "Wrong published path");
        }
        require(read_file(parent / "game.iso") == "complete", "Retry contents incorrect");

        // A collision in a multi-file set must be found before any move.
        {
            OutputStage stage(parent);
            write_file(stage.root() / "other.1.iso", "first");
            write_file(stage.root() / "other.2.iso", "second");
            write_file(parent / "other.2.iso", "existing");
            bool failed = false;
            try { stage.publish({stage.root() / "other.1.iso", stage.root() / "other.2.iso"}); }
            catch (const std::exception&) { failed = true; }
            require(failed && !fs::exists(parent / "other.1.iso") &&
                    read_file(parent / "other.2.iso") == "existing", "Publication preflight failed");
        }
        // Exercise zero-padding and publication of ten small split parts.
        {
            OutputStage stage(parent);
            split::ofstream out(stage.root() / "multi.iso", 4);
            const std::string data = "0123456789012345678901234567890123456789";
            out.write(data.data(), data.size());
            out.close();
            const auto paths = stage.publish(out.paths());
            require(paths.size() == 10 && paths.front().filename() == "multi.01.iso" &&
                    paths.back().filename() == "multi.10.iso", "Split filenames wrong");
            std::string joined;
            for (const auto& path : paths)
                joined += read_file(path);
            require(joined == data, "Split contents wrong");
        }
        // A directory is published as one complete tree.
        {
            OutputStage stage(parent);
            const auto dir = stage.root() / "folder";
            fs::create_directory(dir);
            write_file(dir / "data.bin", "payload");
            stage.publish({dir});
        }
        require(read_file(parent / "folder" / "data.bin") == "payload", "Directory publication failed");
        std::cout << "PASS: interrupted output, retry, close failure, collision, split and directory publication\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
