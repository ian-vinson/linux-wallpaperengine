#include "WallpaperParser.h"

#include <set>

#include "ObjectParser.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/FileSystem/Container.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine::Data::Parsers;

WallpaperUniquePtr WallpaperParser::parse (const JSON& file, Project& project) {
    switch (project.type) {
	case Project::Type_Scene:
	    return parseScene (file, project);
	case Project::Type_Video:
	    return parseVideo (file, project);
	case Project::Type_Web:
	    return parseWeb (file, project);
	default:
	    sLog.exception ("Unexpected project type value found... This is likely a bug");
    }
}

SceneUniquePtr WallpaperParser::parseScene (const JSON& file, Project& project) {
    const auto scene = WallpaperEngine::Data::JSON::parseLenient (project.assetLocator->readString (file));
    const auto camera = scene.require ("camera", "Scenes must have a camera section");
    const auto general = scene.require ("general", "Scenes must have a general section");
    const auto projection = general.optional ("orthogonalprojection");
    const auto objects = scene.require ("objects", "Scenes must have an objects section");
    const auto& properties = project.properties;
    const auto lightConfig = general.find ("lightconfig");
    const auto lightPlaces = [&] (const std::string& type) {
	if (lightConfig == general.end () || !lightConfig->is_object ()) {
	    return 0;
	}
	const auto places = lightConfig->find (type);
	return places != lightConfig->end () && places->is_number () ? places->get<int> () : 0;
    };

    const auto parseFog = [&] (const std::string& name, const float end) {
	return SceneData::Fog {
	    .enabled = general.user (name, properties, false),
	    .start = general.user (name + "start", properties, 1.0f),
	    .end = general.user (name + "end", properties, end),
	    .startDensity = general.user (name + "startdensity", properties, 0.0f),
	    .endDensity = general.user (name + "enddensity", properties, 1.0f),
	    .color = general.user (name + "color", properties, glm::vec3 (0.0f)),
	};
    };

    // TODO: FIND IF THESE DEFAULTS ARE SENSIBLE OR NOT AND PERFORM PROPER VALIDATION WHEN CAMERA PREVIEW AND CAMERA
    // PARALLAX ARE PRESENT

    return std::make_unique <Scene> (
        WallpaperData {
            .filename = file.get<std::string> (),
            .project = project
        }, SceneData {
            .colors = {
                .ambient  = general.user ("ambientcolor", properties, glm::vec3 (0.0f)),
                .skylight = general.user ("skylightcolor", properties, glm::vec3 (0.0f)),
                .clear = general.user ("clearcolor", properties, glm::vec3 (1.0f)),
                .clearEnabled = general.user ("clearenabled", properties, true),
            },
            .lights = {
                .directional = lightPlaces ("directional"),
                .directionalShadow = lightPlaces ("directionalshadow"),
            },
            .fogDistance = parseFog ("fogdistance", 5.0f),
            .fogHeight = parseFog ("fogheight", -3.0f),
            .transparentSorting = general.user ("transparentsorting", properties, false),
            .camera = {
                .fade = general.user ("camerafade", properties, false),
                .preview = general.optional ("camerapreview", false),
                .bloom = {
                    .enabled = general.user ("bloom", properties, false),
                    .strength = general.user ("bloomstrength", properties, 2.0f),
                    .threshold = general.user ("bloomthreshold", properties, 0.65f),
                    .hdr = general.user ("hdr", properties, false)->value->getBool (),
                    .hdrStrength = general.user ("bloomhdrstrength", properties, 2.0f),
                    .hdrThreshold = general.user ("bloomhdrthreshold", properties, 1.0f),
                    .hdrFeather = general.user ("bloomhdrfeather", properties, 0.1f),
                    .hdrScatter = general.user ("bloomhdrscatter", properties, 1.619f),
                    .hdrIterations = general.user ("bloomhdriterations", properties, 8),
                    .tint = general.user ("bloomtint", properties, glm::vec3 (1.0f)),
                },
                .parallax = {
                    .enabled = general.user ("cameraparallax", properties, false),
                    .amount = general.user ("cameraparallaxamount", properties, 1.0f),
                    .delay = general.user ("cameraparallaxdelay", properties, 0.0f),
                    .mouseInfluence = general.user ("cameraparallaxmouseinfluence", properties, 1.0f),
                },
                .shake = {
                    .enabled = general.user ("camerashake", properties, false),
                    .amplitude = general.user ("camerashakeamplitude", properties, 0.0f),
                    .roughness = general.user ("camerashakeroughness", properties, 0.0f),
                    .speed = general.user ("camerashakespeed", properties, 0.0f),
                },
                .configuration = {
                    .center = camera.require <glm::vec3> ("center", "Camera must have a center position"),
                    .eye = camera.require <glm::vec3> ("eye", "Camera must have an eye position"),
                    .up = camera.require <glm::vec3> ("up", "Camera must have an up position"),
                },
                .projection = {
                    .width  = (projection.has_value () && !projection->optional ("auto", false)) ? projection->require <int> ("width",  "Projection must have a width") : 0,
                    .height = (projection.has_value () && !projection->optional ("auto", false)) ? projection->require <int> ("height", "Projection must have a height") : 0,
                    .isAuto = projection.has_value () && projection->optional ("auto", false),
                    .hasOrthogonal = projection.has_value (),
                    .perspectiveOverrideFov = general.optional ("perspectiveoverridefov", 95.0f),
                    .nearz = general.user ("nearz", properties, 0.0f),
                    .farz = general.user ("farz", properties, 10000.0f),
                    .fov = general.user ("fov", properties, 50.0f),
                    .zoom = general.user ("zoom", properties, 1.0f)
                }
            },
            .objects = parseObjects (objects, project),
        }
    );
}

VideoUniquePtr WallpaperParser::parseVideo (const JSON& file, Project& project) {
    return std::make_unique<Video> (WallpaperData { .filename = file, .project = project });
}

WebUniquePtr WallpaperParser::parseWeb (const JSON& file, Project& project) {
    return std::make_unique<Web> (WallpaperData {
	.filename = file,
	.project = project,
    });
}

ObjectList WallpaperParser::parseObjects (const JSON& objects, const Project& project) {
    ObjectList result = {};
    std::set<int> used;

    for (const auto& cur : objects) {
	for (const int id : ObjectParser::parseDependencies (cur)) {
	    if (cur.optional ("id", -1) != id) {
		used.insert (id);
	    }
	}
    }

    for (const auto& cur : objects) {
	try {
	    auto obj = ObjectParser::parse (cur, project, used.contains (cur.optional ("id", -1)));
	    if (obj != nullptr) {
		result.emplace_back (std::move (obj));
	    }
	} catch (const std::exception& e) {
	    sLog.error ("Failed to parse object, skipping: ", e.what ());
	}
    }

    return result;
}