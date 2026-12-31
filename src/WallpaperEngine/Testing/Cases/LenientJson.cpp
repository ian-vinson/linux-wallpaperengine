#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Data/JSON.h"

#include <vector>

using WallpaperEngine::Data::JSON::parseLenient;

TEST_CASE ("Numbers can start with zeros and lists can end with a comma", "[json]") {
    const auto data = parseLenient (
	R"({"range":[0,01],"small":-007.05,"power":1e-05,"zero":00,"text":"01, 02,]","last":[10,200,],})"
    );

    CHECK (data["range"][1] == 1);
    CHECK (data["small"] == -7.05);
    CHECK (data["power"] == 1e-05);
    CHECK (data["zero"] == 0);
    CHECK (data["text"] == "01, 02,]");
    CHECK (data["last"] == std::vector<int> { 10, 200 });
}

TEST_CASE ("What can't be understood is still an error", "[json]") {
    // the running program ignores such a setting, too
    CHECK_THROWS (parseLenient (R"({"default":1,"options":{Color":0}})"));
    CHECK_THROWS (parseLenient (R"({"range":[0,01],"label":"abc,"group":"x"})"));
}
