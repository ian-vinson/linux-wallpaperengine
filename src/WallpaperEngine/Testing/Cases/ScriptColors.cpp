#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Scripting/Modules/ColorModule.h"

using WallpaperEngine::Scripting::Modules::ColorModule;

namespace {
void check (const glm::dvec3& found, const glm::dvec3& expected) {
    for (int part = 0; part < 3; part++) {
	CHECK (found[part] == Catch::Approx (expected[part]).margin (0.004));
    }
}
} // namespace

// the expected values are what Wallpaper Engine shows for the same scripts
TEST_CASE ("Hues of scripts go around once from 0 to 1") {
    check (ColorModule::toRgb ({ 0.55, 1.0, 1.0 }), { 0.0, 0.7, 1.0 });
    check (ColorModule::toRgb ({ 0.1, 1.0, 1.0 }), { 1.0, 0.6, 0.0 });
    check (ColorModule::toRgb ({ 1.0, 1.0, 1.0 }), { 1.0, 0.0, 0.0 });
}

TEST_CASE ("Hues of scripts can be any number") {
    check (ColorModule::toRgb ({ 1.3, 0.8, 0.9 }), ColorModule::toRgb ({ 0.3, 0.8, 0.9 }));
    check (ColorModule::toRgb ({ -0.2, 0.8, 0.9 }), { 0.756, 0.18, 0.9 });
    check (ColorModule::toRgb ({ 120.0, 1.0, 1.0 }), { 1.0, 0.0, 0.0 });
    check (ColorModule::toRgb ({ 7.7, 1.0, 1.0 }), { 0.2, 0.0, 1.0 });
}

TEST_CASE ("Colors of scripts can be turned into hues and back") {
    check (ColorModule::toHsv ({ 0.1, 0.6, 0.9 }), { 0.5625, 0.889, 0.9 });
    check (ColorModule::toHsv ({ 0.9, 0.1, 0.5 }), { 0.9167, 0.889, 0.9 });
    check (ColorModule::toHsv ({ 0.4, 0.4, 0.4 }), { 0.0, 0.0, 0.4 });
    check (ColorModule::toHsv ({ 0.0, 0.0, 0.0 }), { 0.0, 0.0, 0.0 });

    for (const glm::dvec3 color :
	 { glm::dvec3 (0.2, 0.7, 0.3), glm::dvec3 (0.9, 0.3, 0.8), glm::dvec3 (0.6, 0.5, 0.1) }) {
	check (ColorModule::toRgb (ColorModule::toHsv (color)), color);
    }
}
