#include "TitleHelper/TitleDatabase.h"

#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void write(const fs::path& path, const std::string& text)
{
    std::ofstream out(path, std::ios::binary);
    out << text;
    require(static_cast<bool>(out), "Could not write test fixture");
}

int main(int argc, char** argv)
{
    try {
        TitleDatabase db;
        std::string error;
        if (argc == 3 && std::string(argv[1]) == "--database") {
            const auto path = fs::path(argv[2]);
            if (!db.load(path, error))
                throw std::runtime_error(error);
            std::cout << "Loaded " << db.size() << " records\n";
            for (const auto* id : {"45410950", "4D5307E6", "4D53085B"}) {
                auto title = db.lookup(id);
                std::cout << id << ": " << title.value_or("Not found or ambiguous") << '\n';
            }
            return 0;
        }
        require(argc == 2, "Expected CTest fixture directory or --database PATH");
        const fs::path dir = fs::path(argv[1]) / "title-db-fixtures";
        fs::create_directories(dir);
        const auto valid = dir / "valid.json";
        write(valid, R"json([
            {"id":"1234ABCD","title":" Test Game ","alternative_id":["1234abcd","11111111","22222222"],"media_id":["ABCDEF01"]},
            {"id":"22222222","title":"Exact Match","alternative_id":[],"media_id":[]},
            {"id":"33333333","title":"Other Game","alternative_id":["11111111"],"media_id":["ABCDEF02"]},
            {"id":"1234ABCD","title":"Special Edition","alternative_id":[],"media_id":["ABCDEF03"]},
            {"id":"44444444","title":"Standalone"},
            {"id":"invalid","title":"Bad ID"},
            {"id":"55555555","title":"   "},
            {"id":"66666666","title":42}
        ])json");
        require(db.load(valid, error), "Valid index did not load");
        require(db.size() == 5, "Wrong valid record count");
        require(db.lookup("1234abcd", "abcdef01") == "Test Game", "Trim/case/media match failed");
        require(db.lookup("1234ABCD", "ABCDEF03") == "Special Edition", "Media disambiguation failed");
        require(!db.lookup("1234ABCD"), "Ambiguous exact match must not guess");
        require(db.lookup("22222222", "ABCDEF01") == "Exact Match", "Exact ID must outrank alias");
        require(!db.lookup("11111111"), "Ambiguous alias must not guess");
        require(db.lookup("11111111", "ABCDEF02") == "Other Game", "Alias/media match failed");
        require(db.lookup("44444444") == "Standalone", "Missing optional arrays failed");
        require(!db.lookup("00000000"), "Unknown title returned a match");
        require(!db.lookup("invalid"), "Invalid title returned a match");
        const auto bad = dir / "bad.json";
        for (const auto* content : {"<html>error</html>", "{", "{}", "[]", "[{\"id\":\"bad\"}]"}) {
            write(bad, content);
            require(!db.load(bad, error) && !error.empty(), "Bad database accepted");
            require(db.size() == 5 && db.lookup("44444444") == "Standalone",
                    "Failed reload destroyed valid data");
        }
        const auto missing = dir / "missing.json";
        require(!db.load(missing, error), "Missing database accepted");
        require(db.size() == 5, "Missing reload destroyed valid data");
        TitleDatabase empty;
        require(!empty.load(missing, error) && !empty.lookup("44444444"), "Missing initial database failed");
        std::cout << "PASS: local index validation, exact/alias/media lookup, ambiguity, and failed reload\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
