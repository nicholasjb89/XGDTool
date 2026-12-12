#include "ImageExtractor/ExtractionPath.h"
#include "InputHelper/OutputStage.h"
#include <fstream>
#include <iostream>
#include <vector>

namespace fs = std::filesystem;
static void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
template<class F> static void rejects(F&& fn)
{
    bool rejected = false;
    try { fn(); } catch (const std::exception&) { rejected = true; }
    require(rejected, "Expected invalid path to be rejected");
}

int main(int argc, char** argv)
{
    try {
        require(argc == 2, "Expected CTest workspace");
        const std::vector<std::string> bad = {
            "", ".", "..", "sub/file", "sub\\file", "C:relative",
            "file:stream", "trailing.", "trailing ", "a?b", "a*b",
            "a\"b", "a<b", "a>b", "a|b", "a\nb", std::string("a\0b", 3),
            "CON", "con.txt", "PRN", "aux .txt", "NuL.bin", "COM1",
            "lpt9.txt", "CONIN$", "CONOUT$", "COM\xC2\xB9.txt"
        };
        for (const auto& name : bad)
            rejects([&] { ExtractionPath::component(name); });
        for (const std::string name : {"default.xex", "release..notes", "data file.bin",
                                       ".hidden", "COM10.txt", "ordinary.bin"})
            require(ExtractionPath::component(name) == fs::path(name), "Safe name rejected");
        OutputStage workspace(fs::absolute(argv[1]));
        const auto outside = workspace.root() / "outside";
        fs::create_directory(outside);
        const auto sentinel = outside / "keep.txt";
        std::ofstream(sentinel) << "unchanged";
        const auto root = workspace.root() / "extract";
        const auto cwd = fs::current_path();
        ExtractionPath::Destination output(root);
        output.create_directory("assets");
        output.create_directory(fs::path("assets") / "nested");
        const auto file = output.new_file(fs::path("assets") / "nested" / "empty.bin");
        { std::ofstream stream(file); require(stream.is_open(), "Cannot create test file"); }
        require(fs::is_regular_file(file), "Empty file missing");
        rejects([&] { output.new_file(fs::path("..") / "outside" / "keep.txt"); });
        rejects([&] { output.new_file(sentinel); });
        rejects([&] { output.new_file(fs::path("missing") / "file"); });
        rejects([&] { output.create_directory("ASSETS"); });
        rejects([&] { output.new_file("assets"); });
        rejects([&] { output.new_file(fs::path("assets") / "nested" / "EMPTY.BIN"); });
        rejects([&] { ExtractionPath::Destination nonempty(outside); });
        std::ofstream(root / "existing.bin") << "keep";
        rejects([&] { output.new_file("existing.bin"); });
        std::error_code ec;
        fs::create_symlink(sentinel, root / "leaf-link", ec);
        if (!ec) rejects([&] { output.new_file("leaf-link"); });
        output.create_directory("redirected");
        fs::remove(root / "redirected");
        ec.clear();
        fs::create_directory_symlink(outside, root / "redirected", ec);
        if (!ec) {
            rejects([&] { output.new_file(fs::path("redirected") / "keep.txt"); });
            rejects([&] { ExtractionPath::Destination linked_root(root / "redirected"); });
        }
        std::string contents;
        std::ifstream(sentinel) >> contents;
        require(contents == "unchanged", "Outside file changed");
        require(fs::current_path() == cwd, "Working directory changed");
        std::cout << "PASS: extraction path policy, containment and collisions\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
