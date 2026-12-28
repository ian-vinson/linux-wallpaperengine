#include <algorithm>
#include <cctype>
#include <sstream>

#include "ProjectParser.h"
#include "WallpaperEngine/Logging/Log.h"

#include "WallpaperParser.h"

#include "PropertyParser.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/FileSystem/Container.h"

using namespace WallpaperEngine::Data::Parsers;

static int backgroundId = 0;

std::string ProjectParser::idFromFolder (const std::filesystem::path& folder) {
    const auto name = folder.filename ().string ();

    // the workshop names its folders like this
    if (!name.empty () && std::ranges::all_of (name, [] (const unsigned char c) { return std::isdigit (c) != 0; })) {
	return name;
    }

    // FNV-1a, because it has to be the same in every process and every version
    uint64_t hash = 0xcbf29ce484222325;
    for (const unsigned char c : folder.string ()) {
	hash = (hash ^ c) * 0x100000001b3;
    }

    std::ostringstream id;
    id << "local" << std::hex << hash;
    return id.str ();
}

ProjectUniquePtr ProjectParser::parse (const JSON& data, AssetLocatorUniquePtr container) {
    const auto general = data.optional ("general");
    const auto workshopId = data.optional ("workshopid");
    std::string actualWorkshopId;
    auto type = data.require<std::string> ("type", "Project type missing");

    if (workshopId.has_value ()) {
	if (workshopId->is_number ()) {
	    actualWorkshopId = std::to_string (workshopId->get<int64_t> ());
	} else if (workshopId->is_string ()) {
	    actualWorkshopId = workshopId->get<std::string> ();
	} else {
	    sLog.error ("Invalid workshop id: ", workshopId->dump ());
	}
    }

    // saved data belongs to this, so it has to be the same the next time
    if (actualWorkshopId.empty ()) {
	try {
	    actualWorkshopId = idFromFolder (container->physicalPath ("project.json").parent_path ());
	} catch (const std::exception&) {
	    // single files have no project.json
	    actualWorkshopId = std::to_string (--backgroundId);
	}
    }

    // lowercase for consistency
    std::ranges::transform (type, type.begin (), tolower);

    auto result = std::make_unique<Project> (Project {
	.title = data.require<std::string> ("title", "Project title missing"),
	.type = parseType (type),
	.workshopId = actualWorkshopId,
	.supportsAudioProcessing = general.has_value () && general.value ().optional ("supportsaudioprocessing", false),
	.properties = parseProperties (general),
	.assetLocator = std::move (container),
    });

    result->wallpaper = WallpaperParser::parse (data.require ("file", "Project's main file missing"), *result);

    return result;
}

Project::Type ProjectParser::parseType (const std::string& type) {
    if (type == "scene") {
	return Project::Type_Scene;
    }

    if (type == "video") {
	return Project::Type_Video;
    }

    if (type == "web") {
	return Project::Type_Web;
    }

    sLog.exception ("Unsupported project type ", type);
}

Properties ProjectParser::parseProperties (const std::optional<JSON>& data) {
    if (!data.has_value ()) {
	return {};
    }

    const auto properties = data.value ().optional ("properties");

    if (!properties.has_value ()) {
	return {};
    }

    Properties result = {};

    for (const auto& cur : properties.value ().items ()) {
	// Baseline safety net: a single malformed property (an unexpected value type not already
	// coerced/handled inside PropertyParser) must never take down the whole wallpaper. Skip
	// just that property and keep going, rather than letting the exception propagate and abort
	// loading everything else.
	try {
	    const auto& property = PropertyParser::parse (cur.value (), cur.key ());

	    // ignore properties that failed, these are generally groups
	    if (property == nullptr) {
		continue;
	    }

	    result.emplace (cur.key (), property);
	} catch (const std::exception& e) {
	    sLog.error ("Skipping malformed property '", cur.key (), "': ", e.what ());
	}
    }

    return result;
}
