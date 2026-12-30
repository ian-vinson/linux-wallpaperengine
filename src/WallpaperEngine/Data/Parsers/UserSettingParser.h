#pragma once

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Types.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"

namespace WallpaperEngine::Data::Parsers {
using json = WallpaperEngine::Data::JSON::JSON;
using namespace WallpaperEngine::Data::Model;

class UserSettingParser {
public:
    /** @param anyType Settings of scripts take over options of the user whatever they are, the others only what fits */
    static UserSettingUniquePtr
    parse (const json& data, const Properties& properties, bool expectColor = false, bool anyType = false);
};
} // namespace WallpaperEngine::Data::Parsers
