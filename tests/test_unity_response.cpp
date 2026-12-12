#include "TitleHelper/UnityResponse.h"
#include <iostream>

int main()
{
    using UnityResponse::title_name;
    auto check = [](const std::string& input, const std::string& media, const std::string& expected) {
        const auto actual = title_name(input, media);
        if (actual != expected) {
            std::cerr << "Expected [" << expected << "], got [" << actual << "]\n";
            return false;
        }
        return true;
    };
    bool ok = true;
    for (const auto* input : {"", "<html>unavailable</html>", "{", "null", "[]", "{}", R"({"MediaIDS":1})",
                              R"({"MediaIDS":[null,{},{"Updates":[{"Name":123},null,{"Name":" "}]}]})"})
        ok &= check(input, "ABCDEF01", "");
    const std::string valid = R"({"MediaIDS":[{"MediaID":"11111111","Updates":[{"Name":"Other"}]},{"MediaID":"abcdef01","Updates":[{"Name":" Game "},{"Name":"Game"}]}]})";
    ok &= check(valid, "ABCDEF01", "Game");
    ok &= check(valid, "22222222", "");
    ok &= check(R"({"MediaIDS":[{"Updates":[{"Name":"Game"}]}]})", "ABCDEF01", "Game");
    ok &= check(R"({"MediaIDS":[{"MediaID":"ABCDEF01","Updates":[{"Name":"Game"},{"Name":"Different"}]}]})", "ABCDEF01", "");
    return ok ? 0 : 1;
}
