#include "GUI/GameListCsv.h"
#include <sstream>
#include <iostream>

int main()
{
    std::ostringstream out;
    GameListCsv::write_row(out, {"simple", "with,comma", "a\"b", "line\nbreak", "", "\xC3\xA9"});
    if (out.str() != "\"simple\",\"with,comma\",\"a\"\"b\",\"line\nbreak\",\"\",\"\xC3\xA9\"\r\n")
    {
        std::cerr << "CSV encoding mismatch\n";
        return 1;
    }
    const auto& header = GameListCsv::header();
    if (header.size() != 11 || header[6] != "source_path" ||
        header[8] != "output_path" || header[9] != "status")
        return 1;
    std::cout << "PASS: GUI CSV field quoting and schema\n";
    return 0;
}
