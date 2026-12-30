#include "ObjectParser.h"
#include "DynamicValueParser.h"
#include "EffectParser.h"
#include "MaterialParser.h"
#include "MdlvMeshParser.h"
#include "ModelParser.h"

#include "ShaderConstantParser.h"
#include "TextureParser.h"
#include "UserSettingParser.h"
#include "WallpaperEngine/Data/Builders/ColorBuilder.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Logging/Log.h"

#include <glm/gtc/constants.hpp>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>

using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Model;

[[maybe_unused]] static float safeGetFloat (const JSON& j, float defaultVal = 0.0f) {
    if (j.is_number ()) return j.get<float> ();
    if (j.is_string ()) {
        try { return std::stof (j.get<std::string> ()); }
        catch (...) { return defaultVal; }
    }
    return defaultVal;
}

ObjectUniquePtr ObjectParser::parse (const JSON& it, const Project& project, const bool usedByOthers) {
    const auto imageIt = it.find ("image");
    const auto soundIt = it.find ("sound");
    const auto particleIt = it.find ("particle");
    const auto textIt = it.find ("text");
    const auto lightIt = it.find ("light");
    const auto shapeIt = it.find ("shape");
    const auto cameraIt = it.find ("camera");
    const auto modelIt = it.find ("model");
    // Only an inline definition or a file path is a particle system; other objects (text
    // objects, for example) can carry a placeholder like "particle": "None".
    const bool hasParticle = particleIt != it.end ()
	&& (particleIt->is_object ()
	    || (particleIt->is_string () && !particleIt->get<std::string> ().empty ()
		&& particleIt->get<std::string> () != "None"));

    // Parse base object data
    // Some particle objects have numeric 'name' fields, so handle type mismatches gracefully
    ObjectData basedata;
    try {
	basedata = ObjectData {
	    .id = it.require<int> ("id", "Object must have an id"),
	    .name = it.require<std::string> ("name", "Object must have a name"),
	    .dependencies = parseDependencies (it),
	    .parent = it.optional<int> ("parent"),
	    .origin = it.user ("origin", project.properties, glm::vec3 (0.0f)),
	    .groupScale = it.user ("scale", project.properties, glm::vec3 (1.0f)),
	    .groupAngles = it.user ("angles", project.properties, glm::vec3 (0.0f)),
	    .groupVisible = it.user ("visible", project.properties, true),
	    .parallaxDepth = it.user ("parallaxDepth", project.properties, glm::vec2 (1.0f)),
	    .attachment = it.optional ("attachment", std::string ()),
	};
    } catch (const std::exception& e) {
	sLog.error ("Error parsing object base data: ", e.what ());
	const auto idIt = it.find ("id");
	const auto nameIt = it.find ("name");
	int id = (idIt != it.end () && idIt->is_number ()) ? idIt->get<int> () : -1;
	std::string name = "unknown";
	if (nameIt != it.end ()) {
	    if (nameIt->is_string ()) {
		name = nameIt->get<std::string> ();
	    } else if (nameIt->is_number ()) {
		name = std::to_string (nameIt->get<int> ());
	    }
	}
	basedata = ObjectData {
	    .id = id,
	    .name = name,
	    .dependencies = parseDependencies (it),
	    .parent = it.optional<int> ("parent"),
	    .origin = it.user ("origin", project.properties, glm::vec3 (0.0f)),
	    .groupScale = it.user ("scale", project.properties, glm::vec3 (1.0f)),
	    .groupAngles = it.user ("angles", project.properties, glm::vec3 (0.0f)),
	    .groupVisible = it.user ("visible", project.properties, true),
	    .parallaxDepth = it.user ("parallaxDepth", project.properties, glm::vec2 (1.0f)),
	    .attachment = it.optional ("attachment", std::string ()),
	};
    }

    if (imageIt != it.end () && imageIt->is_string ()) {
	return parseImage (it, project, std::move (basedata), *imageIt);
    } else if (soundIt != it.end () && soundIt->is_array ()) {
	return parseSound (it, project, std::move (basedata));
    } else if (hasParticle) {
	return parseParticle (it, project, std::move (basedata));
    } else if (textIt != it.end ()) {
	return parseText (it, project, std::move (basedata), usedByOthers);
    } else if (cameraIt != it.end () && cameraIt->is_string ()) {
	return parseCamera (it, project, std::move (basedata));
    } else if (modelIt != it.end () && modelIt->is_string ()) {
	auto model3D = parseModel3D (it, project, std::move (basedata), *modelIt);
	if (model3D != nullptr) {
	    return model3D;
	}
	// The referenced .mdl has an "MDLS" skeleton section (rigged/animated model, out of
	// scope) or couldn't be read/parsed at all -- fall through to the exact same typeless
	// placeholder every other unrecognized object gets. basedata was already moved into
	// parseModel3D above, so rebuild it fresh from `it` rather than reusing it.
	return std::make_unique<Object> (ObjectData {
	    .id = it.require<int> ("id", "Object must have an id"),
	    .name = it.require<std::string> ("name", "Object must have a name"),
	    .dependencies = parseDependencies (it),
	    .parent = it.optional<int> ("parent"),
	    .origin = it.user ("origin", project.properties, glm::vec3 (0.0f)),
	    .groupScale = it.user ("scale", project.properties, glm::vec3 (1.0f)),
	    .groupAngles = it.user ("angles", project.properties, glm::vec3 (0.0f)),
	    .groupVisible = it.user ("visible", project.properties, true),
	    .parallaxDepth = it.user ("parallaxDepth", project.properties, glm::vec2 (1.0f)),
	    .attachment = it.optional ("attachment", std::string ()),
	});
    } else if (lightIt != it.end ()) {
	static const std::map<std::string, LightType> types = {
	    { "point", LightType::Legacy },
	    { "lpoint", LightType::Point },
	    { "lspot", LightType::Spot },
	    { "ltube", LightType::Tube },
	    { "ldirectional", LightType::Directional },
	};
	const auto type = lightIt->is_string () ? types.find (lightIt->get<std::string> ()) : types.end ();

	if (type != types.end ()) {
	    return parseLight (it, project, std::move (basedata), type->second);
	}
	sLog.error ("Unknown type of light, object ", basedata.id, ": ", lightIt->dump ());
    } else if (shapeIt != it.end ()) {
	if (shapeIt->is_string () && shapeIt->get<std::string> () == "quad") {
	    return parseShape (it, project, std::move (basedata));
	}
	sLog.error ("Unknown shape, object ", basedata.id, ": ", shapeIt->dump ());
    } else {
	// Suppress the warning for typeless objects that carry only known annotation fields:
	//   solid=true      — compositor sort hint (already suppresses when true)
	//   fullscreenlayer — full-screen overlay marker; treated as a no-op placeholder here
	//   disablepropagation — property-propagation flag on every modern scene object
	//   ledsource       — hardware LED output flag; irrelevant on Linux
	//   config          — composelayer pass-through config dict; safely ignored
	const bool knownHintOnly = it.find ("fullscreenlayer") != it.end ()
	                        || it.find ("disablepropagation") != it.end ()
	                        || it.find ("ledsource") != it.end ()
	                        || it.find ("config") != it.end ();
	// Also suppress for pure group/anchor objects that have no type-discriminating field at
	// all.  These are organisational containers (parallaxDepth groups, parent anchors, etc.)
	// that WE silently skips — they only ever carry base fields like name/id/parent/angles.
	const bool isPureGroup = imageIt == it.end ()
	                      && soundIt == it.end ()
	                      && particleIt == it.end ()
	                      && textIt == it.end ()
	                      && lightIt == it.end ()
	                      && shapeIt == it.end ()
	                      && cameraIt == it.end ();
	if (!it.optional ("solid", false) && !knownHintOnly && !isPureGroup) {
	    sLog.error ("Unknown object type found: ", it.dump ());
	}
    }

    return std::make_unique<Object> (std::move (basedata));
}

std::vector<int> ObjectParser::parseDependencies (const JSON& it) {
    const auto dependenciesIt = it.find ("dependencies");

    if (dependenciesIt == it.end () || !dependenciesIt->is_array ()) {
	return {};
    }

    std::vector<int> result = {};

    for (const auto& cur : *dependenciesIt) {
	result.push_back (cur);
    }

    return result;
}

SoundUniquePtr ObjectParser::parseSound (const JSON& it, const Project& project, ObjectData base) {
    const auto soundIt = it.require ("sound", "Object must have a sound");
    std::vector<std::string> sounds = {};

    for (const auto& cur : soundIt) {
	sounds.push_back (cur);
    }

    return std::make_unique<Sound> (
	std::move (base),
	SoundData {
	    .playbackmode = it.optional<std::string> ("playbackmode"),
	    .sounds = sounds,
	    .volume = it.user ("volume", project.properties, 1.0f),
	    .startSilent = it.optional ("startsilent", false),
	}
    );
}

ImageUniquePtr ObjectParser::parseShape (const JSON& it, const Project& project, ObjectData base) {
    const auto& properties = project.properties;
    const auto effects = it.optional ("effects");

    // measured: whatever the effects draw is added to what's behind it, and color, alpha and blend mode of the layer
    // don't matter
    auto material = std::make_unique<Material> ();
    material->filename = "shape";
    material->passes.push_back (
	std::make_unique<MaterialPass> (MaterialPass {
	    .blending = BlendingMode_Additive,
	    .cullmode = CullingMode_Disable,
	    .depthtest = DepthtestMode_Disabled,
	    .depthwrite = DepthwriteMode_Disabled,
	    .shader = "flat",
	    .textures = {},
	    .usertextures = {},
	    .combos = {},
	    .constants = {},
	})
    );
    auto model = std::make_unique<ModelStruct> ();
    model->filename = "shape";
    model->material = std::move (material);

    using Builders::UserSettingBuilder;
    return std::make_unique<Image> (
	std::move (base),
	ImageData {
	    .scale = it.user ("scale", properties, glm::vec3 (1.0f)),
	    .angles = it.user ("angles", properties, glm::vec3 (0.0f)),
	    .visible = it.user ("visible", properties, true),
	    .alpha = UserSettingBuilder::fromValue (0.0f),
	    .color = UserSettingBuilder::fromValue (glm::vec3 (0.0f)),
	    .alignment = "center",
	    .size = it.user ("size", properties, glm::vec2 (0.0f))->value->getVec2 (),
	    .isShape = true,
	    .colorBlendMode = UserSettingBuilder::fromValue (0),
	    .brightness = UserSettingBuilder::fromValue (1.0f),
	    .model = std::move (model),
	    .effects = effects.has_value () ? parseEffects (*effects, project) : std::vector<ImageEffectUniquePtr> {},
	    .animationLayers = {},
	    .solid = it.user ("solid", properties, true),
	    .perspective = it.user ("perspective", properties, false),
	}
    );
}

ImageUniquePtr ObjectParser::parseTextImage (
    const JSON& it, const Project& project, const ObjectData& base, const bool usedByOthers
) {
    const auto effects = it.optional ("effects");
    auto parsed = effects.has_value () ? parseEffects (*effects, project) : std::vector<ImageEffectUniquePtr> {};
    auto blendMode = it.user ("colorBlendMode", project.properties, 0);

    if (parsed.empty () && blendMode->value->getInt () <= 0 && !usedByOthers) {
	return nullptr;
    }

    auto material = std::make_unique<Material> ();
    material->filename = "text";
    material->passes.push_back (
	std::make_unique<MaterialPass> (MaterialPass {
	    .blending = BlendingMode_Translucent,
	    .cullmode = CullingMode_Disable,
	    .depthtest = DepthtestMode_Disabled,
	    .depthwrite = DepthwriteMode_Disabled,
	    .shader = "genericimage2",
	    .textures = {},
	    .usertextures = {},
	    .combos = { { "VERSION", 1 } },
	    .constants = {},
	})
    );
    auto model = std::make_unique<ModelStruct> ();
    model->filename = "text";
    model->material = std::move (material);

    using Builders::UserSettingBuilder;
    // the text layer has the settings that can change, and hands them on
    return std::make_unique<Image> (
	ObjectData {
	    .id = base.id,
	    .name = base.name,
	    .dependencies = {},
	    .parent = base.parent,
	    .origin = UserSettingBuilder::fromValue (glm::vec3 (0.0f)),
	    .groupScale = UserSettingBuilder::fromValue (glm::vec3 (1.0f)),
	    .groupAngles = UserSettingBuilder::fromValue (glm::vec3 (0.0f)),
	    .groupVisible = UserSettingBuilder::fromValue (true),
	    .parallaxDepth = UserSettingBuilder::fromValue (glm::vec2 (1.0f)),
	    .attachment = base.attachment,
	},
	ImageData {
	    .scale = UserSettingBuilder::fromValue (glm::vec3 (1.0f)),
	    .angles = UserSettingBuilder::fromValue (glm::vec3 (0.0f)),
	    .visible = UserSettingBuilder::fromValue (true),
	    .alpha = UserSettingBuilder::fromValue (1.0f),
	    .color = UserSettingBuilder::fromValue (glm::vec3 (1.0f)),
	    .alignment = "center",
	    .size = glm::vec2 (0.0f),
	    .colorBlendMode = std::move (blendMode),
	    // measured: brightness doesn't change texts
	    .brightness = UserSettingBuilder::fromValue (1.0f),
	    .model = std::move (model),
	    .effects = std::move (parsed),
	    .animationLayers = {},
	    .solid = UserSettingBuilder::fromValue (true),
	    .perspective = it.user ("perspective", project.properties, false),
	}
    );
}

TextUniquePtr
ObjectParser::parseText (const JSON& it, const Project& project, ObjectData base, const bool usedByOthers) {
    try {
	auto image = parseTextImage (it, project, base, usedByOthers);

	return std::make_unique<Text> (
	    std::move (base),
	    TextData {
		.text = it.user ("text", project.properties),
		.font = it.optional ("font", std::string ()),
		.pointSize = it.user ("pointsize", project.properties, 32.0f),
		.size = it.optional ("size", glm::vec2 (0.0f)),
		.scale = it.user ("scale", project.properties, glm::vec3 (1.0f)),
		.color = it.color ("color", project.properties, Builders::ColorBuilder::White),
		.alpha = it.user ("alpha", project.properties, 1.0f),
		.visible = it.user ("visible", project.properties, true),
		.alignment = it.optional ("horizontalalign", it.optional ("alignment", std::string ("center"))),
		.verticalalign = it.optional ("verticalalign", std::string ("center")),
		.padding = it.user ("padding", project.properties, glm::vec2 (8.0f)),
		.spacing = it.user ("spacing", project.properties, glm::vec2 (0.0f)),
		.solid = it.user ("solid", project.properties, true),
		.perspective = it.user ("perspective", project.properties, false),
		.opaqueBackground = it.user ("opaquebackground", project.properties, false),
		.backgroundColor = it.user ("backgroundcolor", project.properties, glm::vec3 (0.0f)),
		.limitRows = it.user ("limitrows", project.properties, false),
		.maxRows = it.user ("maxrows", project.properties, 1),
		.limitWidth = it.user ("limitwidth", project.properties, false),
		.maxWidth = it.user ("maxwidth", project.properties, 500.0f),
		.ellipsis = it.user ("limituseellipsis", project.properties, false),
		.blockAlign = it.user ("blockalign", project.properties, false),
		// measured: black, and four pixels wide
		.outline = it.user ("outline", project.properties, false),
		.outlineColor = it.user ("outlinecolor", project.properties, glm::vec3 (0.0f)),
		.outlineThickness = it.user ("outlinethickness", project.properties, 4.0f),
		.image = std::move (image),
	    }
	);
    } catch (const nlohmann::json::exception& e) {
	std::cerr << "WARNING: ObjectParser::parseText failed for object "
		  << "(json exception: " << e.what () << "), skipping" << std::endl;
	return nullptr;
    }
}

ImageUniquePtr
ObjectParser::parseImage (const JSON& it, const Project& project, ObjectData base, const std::string& image) {
    const auto& properties = project.properties;
    const auto& effects = it.optional ("effects");
    const auto& animationLayers = it.optional ("animationlayers");

    ModelUniquePtr model;
    try {
	model = ModelParser::load (project, image);
    } catch (const std::exception& e) {
	std::cerr << "WARNING: Cannot load model '" << image << "': " << e.what () << ", skipping object"
		  << std::endl;
	return nullptr;
    }

    auto result = std::make_unique<Image> (
	std::move (base),
	ImageData {
	    .scale = it.user ("scale", properties, glm::vec3 (1.0f)),
	    .angles = it.user ("angles", properties, glm::vec3 (0.0f)),
	    .visible = it.user ("visible", properties, true),
	    .alpha = it.user ("alpha", properties, 1.0f),
	    .color = it.color ("color", properties, Builders::ColorBuilder::White),
	    .alignment = it.optional ("horizontalalign", it.optional ("alignment", std::string ("center"))),
	    .size = it.user ("size", properties, glm::vec2 (0.0f))->value->getVec2 (),
	    .isEmpty = it.optional ("size").has_value ()
		&& it.user ("size", properties, glm::vec2 (0.0f))->value->getVec2 () == glm::vec2 (0.0f),
	    .copyBackground = it.optional ("copybackground", true),
	    .colorBlendMode = it.user ("colorBlendMode", properties, 0),
	    .brightness = it.user ("brightness", properties, 1.0f),
	    .model = std::move (model),
	    .effects = effects.has_value () ? parseEffects (*effects, project) : std::vector<ImageEffectUniquePtr> {},
	    .animationLayers = animationLayers.has_value () ? parseAnimationLayers (*animationLayers, project)
							    : std::vector<ImageAnimationLayerUniquePtr> {},
	    .solid = it.user ("solid", properties, true),
	    .perspective = it.user ("perspective", properties, false),
	}
    );

    const auto instance = it.optional ("instance");

    if (instance.has_value () && instance->is_object () && !result->model->material->passes.empty ()) {
	auto& firstPass = **result->model->material->passes.begin ();
	const auto instanceTextures = instance->optional ("textures");

	if (instanceTextures.has_value ()) {
	    // these are the layer's own, the material only has a white picture
	    for (const auto& [index, texture] : TextureParser::parseTextureMap (*instanceTextures)) {
		firstPass.textures.insert_or_assign (index, texture);
	    }
	}

	const auto instanceUserTextures = instance->optional ("usertextures");

	if (instanceUserTextures.has_value ()) {
	    for (const auto& [index, texture] : TextureParser::parseTextureMap (*instanceUserTextures)) {
		firstPass.usertextures.insert_or_assign (index, texture);
	    }
	}
    }

    return result;
}

std::vector<ImageEffectUniquePtr> ObjectParser::parseEffects (const JSON& it, const Project& project) {
    if (!it.is_array ()) {
	return {};
    }

    std::vector<ImageEffectUniquePtr> result = {};

    for (const auto& cur : it) {
	// the layer is still there without the effect
	try {
	    result.push_back (parseEffect (cur, project));
	} catch (const std::exception& e) {
	    sLog.error ("Cannot load an effect, skipping it: ", e.what ());
	}
    }

    return result;
}

ImageEffectUniquePtr ObjectParser::parseEffect (const JSON& it, const Project& project) {
    const auto& passsOverrides = it.optional ("passes");
    return std::make_unique<ImageEffect> (ImageEffect {
	.id = it.optional<int> ("id", -1),
	.name = it.optional<std::string> ("name", ""),
	.visible = it.user ("visible", project.properties, true),
	.passOverrides = passsOverrides.has_value () ? parseEffectPassOverrides (passsOverrides.value (), project)
						     : std::vector<ImageEffectPassOverrideUniquePtr> {},
	.effect = EffectParser::load (project, it.require ("file", "Image effect must have an effect")) });
}

std::vector<ImageEffectPassOverrideUniquePtr>
ObjectParser::parseEffectPassOverrides (const JSON& it, const Project& project) {
    if (!it.is_array ()) {
	return {};
    }

    std::vector<ImageEffectPassOverrideUniquePtr> result = {};

    for (const auto& cur : it) {
	result.push_back (parseEffectPass (cur, project));
    }

    return result;
}

ImageEffectPassOverrideUniquePtr ObjectParser::parseEffectPass (const JSON& it, const Project& project) {
    const auto& combos = it.optional ("combos");
    const auto& textures = it.optional ("textures");
    const auto& constants = it.optional ("constantshadervalues");
    const auto& usertextures = it.optional ("usertextures");

    // TODO: PARSE CONSTANT SHADER VALUES AND FIND REFS?
    return std::make_unique<ImageEffectPassOverride> (ImageEffectPassOverride {
	.id = it.optional<int> ("id", -1),
	.combos = combos.has_value () ? parseComboMap (combos.value ()) : ComboMap {},
	.constants
	= constants.has_value () ? ShaderConstantParser::parse (constants.value (), project) : ShaderConstantMap {},
	.textures = textures.has_value () ? TextureParser::parseTextureMap (textures.value ()) : TextureMap {},
	.usertextures
	= usertextures.has_value () ? TextureParser::parseTextureMap (usertextures.value ()) : TextureMap {},
    });
}

ComboMap ObjectParser::parseComboMap (const JSON& it) {
    if (!it.is_object ()) {
	return {};
    }

    ComboMap result = {};

    for (const auto& cur : it.items ()) {
	result.emplace (cur.key (), cur.value ());
    }

    return result;
}

std::vector<ImageAnimationLayerUniquePtr> ObjectParser::parseAnimationLayers (const JSON& it, const Project& project) {
    if (!it.is_array ()) {
	return {};
    }

    std::vector<ImageAnimationLayerUniquePtr> result = {};

    for (const auto& cur : it.items ()) {
	result.push_back (parseAnimationLayer (cur.value (), project));
    }

    return result;
}

ImageAnimationLayerUniquePtr ObjectParser::parseAnimationLayer (const JSON& it, const Project& project) {
    const auto& properties = project.properties;

    return std::make_unique<ImageAnimationLayer> (ImageAnimationLayer {
	.id = it.require<int> ("id", "Animation layer must have an id"),
	.name = it.optional ("name", std::string ()),
	.rate = it.user ("rate", properties, 1.0f),
	.visible = it.user ("visible", properties, false),
	.blend = it.user ("blend", properties, 1.0f),
	.animation = it.user ("animation", properties, 0),
	.additive = it.optional ("additive", false),
    });
}

ParticleUniquePtr ObjectParser::parseParticle (const JSON& it, const Project& project, ObjectData base, const int depth) {
    try {
	const auto& properties = project.properties;
	const auto particleIt = it.find ("particle");

	if (particleIt == it.end ()) {
	    sLog.error ("Particle object must have a particle definition");
	    return std::make_unique<Particle> (
		std::move (base),
		ParticleData {
		    .scale = it.user ("scale", properties, glm::vec3 (1.0f)),
		    .angles = it.user ("angles", properties, glm::vec3 (0.0f)),
		    .visible = it.user ("visible", properties, true),
		    .particleFile = "",
		    .animationMode = "sequence",
		    .sequenceMultiplier = 1.0f,
		    .maxCount = 100,
		    .startTime = 0,
		    .flags = 0,
		    .material = nullptr,
		    .emitters = {},
		    .initializers = {},
		    .operators = {},
		    .renderers = {},
		    .controlPoints = {},
		    .children = {},
		    .instanceOverride = {
		        .enabled = Builders::UserSettingBuilder::fromValue(false),
			.alpha = Builders::UserSettingBuilder::fromValue(1.0f),
			.size = Builders::UserSettingBuilder::fromValue(1.0f),
			.lifetime = Builders::UserSettingBuilder::fromValue(1.0f),
			.rate = Builders::UserSettingBuilder::fromValue(1.0f),
			.speed = Builders::UserSettingBuilder::fromValue(1.0f),
			.count = Builders::UserSettingBuilder::fromValue(1.0f),
			.color = Builders::UserSettingBuilder::fromValue(1.0f),
			.colorn = Builders::UserSettingBuilder::fromValue(1.0f),
		    },
		}
	    );
	}

	std::string particleFile;
	if (particleIt->is_string ()) {
	    particleFile = particleIt->get<std::string> ();
	}

	// Load particle definition from file if it's a string reference
	JSON particleJson = JSON::object ();
	if (!particleFile.empty ()) {
	    try {
		particleJson
		    = WallpaperEngine::Data::JSON::parseLenient (project.assetLocator->readString (particleFile));
	    } catch (std::runtime_error& e) {
		sLog.error ("Cannot load particle file: ", particleFile, " - ", e.what ());
	    }
	} else if (particleIt->is_object ()) {
	    particleJson = *particleIt;
	}

	// Parse emitters (note: field is named "emitter" not "emitters")
	std::vector<ParticleEmitter> emitters;
	const auto emittersIt = particleJson.find ("emitter");
	if (emittersIt != particleJson.end () && emittersIt->is_array ()) {
	    for (const auto& emitter : *emittersIt) {
		emitters.push_back (parseParticleEmitter (emitter));
	    }
	}

	// Parse initializers (note: field is named "initializer" not "initializers")
	std::vector<ParticleInitializerUniquePtr> initializers;
	const auto initializersIt = particleJson.find ("initializer");
	if (initializersIt != particleJson.end () && initializersIt->is_array ()) {
	    for (const auto& initializer : *initializersIt) {
		auto init = parseParticleInitializer (initializer, project.properties);
		if (init) {
		    initializers.push_back (std::move (init));
		}
	    }
	}

	// Parse operators (note: field is named "operator" not "operators")
	std::vector<ParticleOperatorUniquePtr> operators;
	const auto operatorsIt = particleJson.find ("operator");
	if (operatorsIt != particleJson.end () && operatorsIt->is_array ()) {
	    for (const auto& op : *operatorsIt) {
		auto oper = parseParticleOperator (op, project.properties);
		if (oper) {
		    operators.push_back (std::move (oper));
		}
	    }
	}

	// Parse renderers (note: field is named "renderer" not "renderers")
	std::vector<ParticleRenderer> renderers;
	const auto renderersIt = particleJson.find ("renderer");
	if (renderersIt != particleJson.end () && renderersIt->is_array ()) {
	    for (const auto& renderer : *renderersIt) {
		renderers.push_back (parseParticleRenderer (renderer));
	    }
	}

	// Add default sprite renderer if none specified
	if (renderers.empty ()) {
	    renderers.push_back (
		ParticleRenderer {
		    .name = "sprite",
		    .length = 0.05f,
		    .maxLength = 10.0f,
		    .minLength = 0.0f,
		    .subdivision = 1.0f,
		    .segments = 4.0f,
		    .uvScale = 1.0f,
		    .uvScrolling = false,
		    .uvSmoothing = true,
		    .fadeAlpha = false,
		    .fadeSize = false,
		}
	    );
	}

	// Parse control points (note: field is named "controlpoint" not "controlpoints")
	std::vector<ParticleControlPoint> controlPoints;
	const auto controlPointsIt = particleJson.find ("controlpoint");
	if (controlPointsIt != particleJson.end () && controlPointsIt->is_array ()) {
	    for (const auto& cp : *controlPointsIt) {
		controlPoints.push_back (parseParticleControlPoint (cp));
	    }
	}

	// Parse children
	std::vector<ParticleChild> children;
	const auto childrenIt = particleJson.optional ("children");
	if (childrenIt.has_value () && childrenIt->is_array ()) {
	    for (const auto& child : *childrenIt) {
		children.push_back (parseParticleChild (child, project, depth + 1));
	    }
	}

	// Parse instance override
	ParticleInstanceOverride instanceOverride = {
	    .enabled = Builders::UserSettingBuilder::fromValue (false),
	    .alpha = Builders::UserSettingBuilder::fromValue (1.0f),
	    .size = Builders::UserSettingBuilder::fromValue (1.0f),
	    .lifetime = Builders::UserSettingBuilder::fromValue (1.0f),
	    .rate = Builders::UserSettingBuilder::fromValue (1.0f),
	    .speed = Builders::UserSettingBuilder::fromValue (1.0f),
	    .count = Builders::UserSettingBuilder::fromValue (1.0f),
	    .color = Builders::UserSettingBuilder::fromValue (1.0f),
	    .colorn = Builders::UserSettingBuilder::fromValue (1.0f),
	};
	const auto instanceOverrideIt = it.optional ("instanceoverride");
	if (instanceOverrideIt.has_value ()) {
	    instanceOverride = parseParticleInstanceOverride (*instanceOverrideIt, project.properties);
	}

	// Parse material - particles reference materials directly, not models
	ModelUniquePtr material = nullptr;
	const auto materialIt = particleJson.find ("material");
	if (materialIt != particleJson.end () && materialIt->is_string ()) {
	    try {
		std::string materialPath = materialIt->get<std::string> ();

		// Particle materials are stored as just material definitions, not model files
		// So we need to wrap them in a model structure
		auto mat = MaterialParser::load (project, materialPath);

		material = std::make_unique<ModelStruct> (ModelStruct {
		    .filename = materialPath,
		    .material = std::move (mat),
		    .solidlayer = false,
		    .fullscreen = false,
		    .passthrough = false,
		    .autosize = false,
		    .nopadding = false,
		    .width = std::nullopt,
		    .height = std::nullopt,
		    .puppet = std::nullopt,
		});
	    } catch (std::runtime_error& e) {
		sLog.error ("Cannot load particle material: ", materialIt->get<std::string> (), " - ", e.what ());
	    }
	}

	// Parse string fields safely
	std::string animationMode = "sequence";
	const auto animModeIt = particleJson.find ("animationmode");
	if (animModeIt != particleJson.end () && animModeIt->is_string ()) {
	    animationMode = animModeIt->get<std::string> ();
	}

	// Parse numeric fields safely
	float sequenceMultiplier = 1.0f;
	uint32_t maxCount = 100;
	float startTime = 0.0f;
	uint32_t flags = 0;

	const auto seqMultIt = particleJson.find ("sequencemultiplier");
	if (seqMultIt != particleJson.end () && seqMultIt->is_number ()) {
	    sequenceMultiplier = seqMultIt->get<float> ();
	}

	const auto maxCountIt = particleJson.find ("maxcount");
	if (maxCountIt != particleJson.end () && maxCountIt->is_number ()) {
	    maxCount = maxCountIt->get<uint32_t> ();
	}

	const auto startTimeIt = particleJson.find ("starttime");
	if (startTimeIt != particleJson.end () && startTimeIt->is_number ()) {
	    startTime = std::max (0.0f, startTimeIt->get<float> ());
	}

	const auto flagsIt = particleJson.find ("flags");
	if (flagsIt != particleJson.end () && flagsIt->is_number ()) {
	    flags = flagsIt->get<uint32_t> ();
	}

	return std::make_unique<Particle> (
	    std::move (base),
	    ParticleData {
		.scale = it.user ("scale", properties, glm::vec3 (1.0f)),
		.angles = it.user ("angles", properties, glm::vec3 (0.0f)),
		.visible = it.user ("visible", properties, true),
		.particleFile = particleFile,
		.animationMode = animationMode,
		.sequenceMultiplier = sequenceMultiplier,
		.maxCount = maxCount,
		.startTime = startTime,
		.flags = flags,
		.material = std::move (material),
		.emitters = std::move (emitters),
		.initializers = std::move (initializers),
		.operators = std::move (operators),
		.renderers = std::move (renderers),
		.controlPoints = std::move (controlPoints),
		.children = std::move (children),
		.instanceOverride = std::move (instanceOverride),
	    }
	);
    } catch (nlohmann::json::exception& e) {
	sLog.error ("Error parsing particle '", base.name, "': ", e.what ());
	sLog.error ("Particle JSON: ", it.dump ());
	throw;
    }
}

namespace {
SoundResponse parseSoundResponse (const JSON& it) {
    SoundResponse result;

    result.mode = it.optional ("audioprocessingmode", result.mode);
    result.exponent = it.optional ("audioprocessingexponent", result.exponent);
    result.first = it.optional ("audioprocessingfrequencystart", result.first);
    result.last = it.optional ("audioprocessingfrequencyend", result.last);

    if (const auto bounds = it.find ("audioprocessingbounds"); bounds != it.end () && bounds->is_string ()) {
	result.bounds = it.optional ("audioprocessingbounds", result.bounds);
    }

    return result;
}
} // namespace

ParticleEmitter ObjectParser::parseParticleEmitter (const JSON& it) {
    // Parse string name safely
    std::string name;
    const auto nameIt = it.find ("name");
    if (nameIt != it.end () && nameIt->is_string ()) {
	name = nameIt->get<std::string> ();
    }

    // Helper lambda to parse vec3 fields that might be strings, arrays, single numbers, or missing
    auto parseVec3 = [&] (const char* fieldName, const glm::vec3& defaultValue) -> glm::vec3 {
	const auto fieldIt = it.find (fieldName);
	if (fieldIt == it.end ()) {
	    return defaultValue;
	}
	if (fieldIt->is_string ()) {
	    return it.optional (fieldName, defaultValue);
	}
	if (fieldIt->is_number ()) {
	    // Single number - use for all components (common for distancemax/distancemin)
	    float val = fieldIt->get<float> ();
	    return glm::vec3 (val, val, val);
	}
	if (fieldIt->is_array () && fieldIt->size () >= 3) {
	    return glm::vec3 ((*fieldIt)[0].get<float> (), (*fieldIt)[1].get<float> (), (*fieldIt)[2].get<float> ());
	}
	return defaultValue;
    };

    auto parseIVec3 = [&] (const char* fieldName, const glm::ivec3& defaultValue) -> glm::ivec3 {
	const auto fieldIt = it.find (fieldName);
	if (fieldIt == it.end ()) {
	    return defaultValue;
	}
	if (fieldIt->is_array () && fieldIt->size () >= 3) {
	    return glm::ivec3 ((*fieldIt)[0].get<int> (), (*fieldIt)[1].get<int> (), (*fieldIt)[2].get<int> ());
	}
	return defaultValue;
    };

    try {
	return ParticleEmitter {
	    .id = it.optional ("id", -1),
	    .name = name,
	    .directions = parseVec3 ("directions", glm::vec3 (1.0f, 1.0f, 0.0f)),
	    .distanceMin = parseVec3 ("distancemin", glm::vec3 (0.0f, 0.0f, 0.0f)),
	    .distanceMax = parseVec3 ("distancemax", glm::vec3 (256.0f, 256.0f, 0.0f)),
	    .origin = parseVec3 ("origin", glm::vec3 (0.0f)),
	    .sign = parseIVec3 ("sign", glm::ivec3 (0)),
	    .instantaneous = it.optional ("instantaneous", 0u),
	    .speedMin = it.optional ("speedmin", 0.0f),
	    .speedMax = it.optional ("speedmax", 0.0f),
	    .rate = it.optional ("rate", 10.0f),
	    .controlPoint = it.optional ("controlpoint", 0),
	    .flags = it.optional ("flags", 0u),
	    .cone = it.optional ("cone", 0.0f),
	    .delay = it.optional ("delay", 0.0f),
	    .duration = it.optional ("duration", 0.0f),
	    .sound = parseSoundResponse (it),
	    .minPeriodicDelay = it.optional ("minperiodicdelay", 1.0f),
	    .maxPeriodicDelay = it.optional ("maxperiodicdelay", 2.0f),
	    .minPeriodicDuration = it.optional ("minperiodicduration", 2.0f),
	    .maxPeriodicDuration = it.optional ("maxperiodicduration", 3.0f),
	};
    } catch (nlohmann::json::exception& e) {
	sLog.error ("Error parsing emitter: ", e.what ());
	sLog.error ("Emitter JSON: ", it.dump ());
	throw;
    }
}

ParticleInitializerUniquePtr ObjectParser::parseParticleInitializer (const JSON& it, const Properties& properties) {
    std::string name = it.optional<std::string> ("name", "");

    if (name == "colorrandom") {
	// unlike every other color, these are written as 0-255
	return std::make_unique<ColorRandomInitializer> (
	    it.color ("min", properties, Builders::ColorBuilder::Black),
	    it.color ("max", properties, Color (255.0f, 255.0f, 255.0f, 1.0f)),
	    it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "sizerandom") {
	return std::make_unique<SizeRandomInitializer> (
	    it.user ("min", properties, 0.0f), it.user ("max", properties, 50.0f),
	    it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "alpharandom") {
	return std::make_unique<AlphaRandomInitializer> (
	    it.user ("min", properties, 0.05f), it.user ("max", properties, 1.0f),
	    it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "lifetimerandom") {
	return std::make_unique<LifetimeRandomInitializer> (
	    it.user ("min", properties, 0.0f), it.user ("max", properties, 1.0f),
	    it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "velocityrandom") {
	return std::make_unique<VelocityRandomInitializer> (
	    it.user ("min", properties, glm::vec3 (-32.0f)), it.user ("max", properties, glm::vec3 (32.0f)),
	    it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "rotationrandom") {
	return std::make_unique<RotationRandomInitializer> (
	    it.user ("min", properties, glm::vec3 (0.0f)),
	    it.user ("max", properties, glm::vec3 (0.0f, 0.0f, glm::two_pi<float> ())),
	    it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "angularvelocityrandom") {
	return std::make_unique<AngularVelocityRandomInitializer> (
	    it.user ("min", properties, glm::vec3 (0.0f, 0.0f, -5.0f)),
	    it.user ("max", properties, glm::vec3 (0.0f, 0.0f, 5.0f)), it.user ("exponent", properties, 1.0f)
	);
    } else if (name == "turbulentvelocityrandom") {
	return std::make_unique<TurbulentVelocityRandomInitializer> (
	    it.user ("speedmin", properties, 100.0f), it.user ("speedmax", properties, 250.0f),
	    it.user ("scale", properties, 1.0f), it.user ("offset", properties, 0.0f),
	    it.user ("forward", properties, glm::vec3 (0.0f, 1.0f, 0.0f)), it.user ("timescale", properties, 1.0f),
	    it.user ("phasemin", properties, 0.0f), it.user ("phasemax", properties, 0.1f),
	    it.user ("right", properties, glm::vec3 (0.0f, 0.0f, 1.0f))
	);
    } else if (name == "mapsequencearoundcontrolpoint") {
	return std::make_unique<MapSequenceAroundControlPointInitializer> (
	    it.user ("controlpoint", properties, 0), it.user ("count", properties, 1),
	    it.user ("speedmin", properties, glm::vec3 (0.0f)), it.user ("speedmax", properties, glm::vec3 (0.0f)),
	    it.user ("axis", properties, glm::vec3 (0.0f, 0.0f, 1.0f)), it.user ("bounds", properties, glm::vec2 (0.0f, 1.0f)),
	    it.optional<std::string> ("limitbehavior", "repeat") == "mirror"
	);
    }

    return nullptr;
}

ParticleOperatorUniquePtr ObjectParser::parseParticleOperator (const JSON& it, const Properties& properties) {
    std::string name = it.optional<std::string> ("name", "");

    if (name == "movement") {
	return std::make_unique<MovementOperator> (
	    it.user ("drag", properties, 0.0f), it.user ("gravity", properties, glm::vec3 (0.0f))
	);
    } else if (name == "angularmovement") {
	return std::make_unique<AngularMovementOperator> (
	    it.user ("drag", properties, 0.0f), it.user ("force", properties, glm::vec3 (0.0f))
	);
    } else if (name == "alphafade") {
	return std::make_unique<AlphaFadeOperator> (
	    it.user ("fadeintime", properties, 0.5f), it.user ("fadeouttime", properties, 0.5f)
	);
    } else if (name == "sizechange") {
	return std::make_unique<SizeChangeOperator> (
	    it.user ("starttime", properties, 0.0f), it.user ("endtime", properties, 1.0f),
	    it.user ("startvalue", properties, 1.0f), it.user ("endvalue", properties, 0.0f)
	);
    } else if (name == "alphachange") {
	return std::make_unique<AlphaChangeOperator> (
	    it.user ("starttime", properties, 0.0f), it.user ("endtime", properties, 1.0f),
	    it.user ("startvalue", properties, 1.0f), it.user ("endvalue", properties, 0.0f)
	);
    } else if (name == "colorchange") {
	return std::make_unique<ColorChangeOperator> (
	    it.user ("starttime", properties, 0.0f), it.user ("endtime", properties, 1.0f),
	    it.user ("startvalue", properties, glm::vec3 (1.0f)), it.user ("endvalue", properties, glm::vec3 (0.0f))
	);
    } else if (name == "turbulence") {
	return std::make_unique<TurbulenceOperator> (
	    it.user ("scale", properties, 0.01f), it.user ("speedmin", properties, 500.0f),
	    it.user ("speedmax", properties, 1000.0f), it.user ("timescale", properties, 20.0f),
	    it.user ("mask", properties, glm::vec3 (1.0f, 1.0f, 0.0f)), it.user ("phasemin", properties, 0.0f),
	    it.user ("phasemax", properties, 0.0f), parseSoundResponse (it)
	);
    } else if (name == "vortex" || name == "vortex_v2") {
	return std::make_unique<VortexOperator> (
	    it.optional ("controlpoint", 0),
	    it.optional ("flags", 0), // 1 = infinite axis, 2 = maintain distance, 4 = ring shape
	    it.user ("axis", properties, glm::vec3 (0.0f, 0.0f, 1.0f)),
	    it.user ("offset", properties, glm::vec3 (0.0f)), it.user ("distanceinner", properties, 500.0f),
	    it.user ("distanceouter", properties, 650.0f), it.user ("speedinner", properties, 2500.0f),
	    it.user ("speedouter", properties, 0.0f), it.user ("centerforce", properties, 1.0f),
	    it.user ("ringradius", properties, 300.0f), it.user ("ringwidth", properties, 50.0f),
	    it.user ("ringpulldistance", properties, 50.0f), it.user ("ringpullforce", properties, 10.0f),
	    parseSoundResponse (it)
	);
    } else if (name == "controlpointattract") {
	return std::make_unique<ControlPointAttractOperator> (
	    it.optional ("controlpoint", 0),
	    it.user ("scale", properties, 512.0f), it.user ("threshold", properties, 512.0f)
	);
    } else if (name == "oscillatealpha") {
	return std::make_unique<OscillateAlphaOperator> (
	    it.user ("frequencymin", properties, 0.0f), it.user ("frequencymax", properties, 10.0f),
	    it.user ("scalemin", properties, 0.0f), it.user ("scalemax", properties, 1.0f),
	    it.user ("phasemin", properties, 0.0f), it.user ("phasemax", properties, glm::two_pi<float> ())
	);
    } else if (name == "oscillatesize") {
	return std::make_unique<OscillateSizeOperator> (
	    it.user ("frequencymin", properties, 0.0f), it.user ("frequencymax", properties, 10.0f),
	    it.user ("scalemin", properties, 0.8f), it.user ("scalemax", properties, 1.2f),
	    it.user ("phasemin", properties, 0.0f), it.user ("phasemax", properties, glm::two_pi<float> ())
	);
    } else if (name == "oscillateposition") {
	return std::make_unique<OscillatePositionOperator> (
	    it.user ("frequencymin", properties, 0.0f), it.user ("frequencymax", properties, 5.0f),
	    it.user ("scalemin", properties, 0.0f), it.user ("scalemax", properties, 10.0f),
	    it.user ("phasemin", properties, 0.0f), it.user ("phasemax", properties, glm::two_pi<float> ()),
	    it.user ("mask", properties, glm::vec3 (1.0f, 1.0f, 0.0f))
	);
    }

    return nullptr;
}

ParticleRenderer ObjectParser::parseParticleRenderer (const JSON& it) {
    std::string name = "sprite";
    const auto nameIt = it.find ("name");
    if (nameIt != it.end () && nameIt->is_string ()) {
	name = nameIt->get<std::string> ();
    }

    // Renderer-type-specific defaults
    float subdivisionDefault = (name == "rope") ? 4.0f : (name == "ropetrail") ? 3.0f : 1.0f;
    float lengthDefault = (name == "ropetrail") ? 1.0f : 0.05f;

    return ParticleRenderer {
	.name = name,
	.length = it.optional ("length", lengthDefault),
	.maxLength = it.optional ("maxlength", 10.0f),
	.minLength = it.optional ("minlength", 0.0f),
	.subdivision = it.optional ("subdivision", subdivisionDefault),
	.segments = it.optional ("segments", 4.0f),
	.uvScale = it.optional ("uvscale", 1.0f),
	.uvScrolling = it.optional ("uvscrolling", false),
	.uvSmoothing = it.optional ("uvsmoothing", true),
	.fadeAlpha = it.optional ("fadealpha", false),
	.fadeSize = it.optional ("fadesize", false),
    };
}

ParticleControlPoint ObjectParser::parseParticleControlPoint (const JSON& it) {
    // Parse offset - can be string "x y z" or array [x,y,z]
    glm::vec3 offset (0.0f);
    const auto offsetIt = it.find ("offset");
    if (offsetIt != it.end ()) {
	if (offsetIt->is_string ()) {
	    // Parse string format "x y z"
	    std::string offsetStr = offsetIt->get<std::string> ();
	    std::istringstream iss (offsetStr);
	    iss >> offset.x >> offset.y >> offset.z;
	} else {
	    // Try parsing as vec3 directly
	    try {
		offset = it.optional ("offset", glm::vec3 (0.0f));
	    } catch (...) {
		offset = glm::vec3 (0.0f);
	    }
	}
    }

    return ParticleControlPoint {
	.id = it.optional ("id", -1),
	.flags = it.optional ("flags", 0u),
	.offset = offset,
	.lockToPointer = it.optional ("locktopointer", false),
    };
}

ParticleChild ObjectParser::parseParticleChild (const JSON& it, const Project& project, const int depth) {
    std::string particleFile = "";
    const auto particleIt = it.find ("particle");
    if (particleIt != it.end () && particleIt->is_string ()) {
	particleFile = particleIt->get<std::string> ();
    }

    std::string type = "static";
    const auto typeIt = it.find ("type");
    if (typeIt != it.end () && typeIt->is_string ()) {
	type = typeIt->get<std::string> ();
    }

    std::string name = "";
    const auto nameIt = it.find ("name");
    if (nameIt != it.end () && nameIt->is_string ()) {
	name = nameIt->get<std::string> ();
    }

    // Helper lambda to parse vec3 fields that might be strings, arrays, single numbers, or missing
    auto parseVec3 = [&] (const char* fieldName, const glm::vec3& defaultValue) -> glm::vec3 {
	const auto fieldIt = it.find (fieldName);
	if (fieldIt == it.end ()) {
	    return defaultValue;
	}
	if (fieldIt->is_string ()) {
	    return it.optional (fieldName, defaultValue);
	}
	if (fieldIt->is_number ()) {
	    // Single number - use for all components
	    float val = fieldIt->get<float> ();
	    return glm::vec3 (val, val, val);
	}
	if (fieldIt->is_array () && fieldIt->size () >= 3) {
	    return glm::vec3 ((*fieldIt)[0].get<float> (), (*fieldIt)[1].get<float> (), (*fieldIt)[2].get<float> ());
	}
	return defaultValue;
    };

    // the file is in the name. Files can name each other, so this has to end somewhere
    constexpr int DEEPEST_CHILD = 8;
    const std::string& file = particleFile.empty () ? name : particleFile;
    std::shared_ptr<Particle> particle = nullptr;
    if (!file.empty () && depth <= DEEPEST_CHILD) {
	JSON child = JSON::object ();
	child["particle"] = file;
	particle = parseParticle (
	    child, project,
	    ObjectData {
		.id = -1,
		.name = file,
		.dependencies = {},
		.parent = std::nullopt,
		.origin = Builders::UserSettingBuilder::fromValue (glm::vec3 (0.0f)),
		.groupScale = Builders::UserSettingBuilder::fromValue (glm::vec3 (1.0f)),
		.groupAngles = Builders::UserSettingBuilder::fromValue (glm::vec3 (0.0f)),
		.groupVisible = Builders::UserSettingBuilder::fromValue (true),
		.parallaxDepth = Builders::UserSettingBuilder::fromValue (glm::vec2 (0.0f)),
	    },
	    depth
	);
    }

    return ParticleChild {
	.type = type,
	.name = name,
	.maxCount = it.optional ("maxcount", 20),
	.controlPointStartIndex = it.optional ("controlpointstartindex", 0),
	.probability = it.optional ("probability", 1.0f),
	.angles = parseVec3 ("angles", glm::vec3 (0.0f)),
	.origin = parseVec3 ("origin", glm::vec3 (0.0f)),
	.scale = parseVec3 ("scale", glm::vec3 (1.0f)),
	.particleFile = particleFile,
	.particle = std::move (particle),
    };
}

ParticleInstanceOverride ObjectParser::parseParticleInstanceOverride (const JSON& it, const Properties& properties) {
    ParticleInstanceOverride result {
	.enabled = it.user ("enabled", properties, true),
	.alpha = it.user ("alpha", properties, 1.0f),
	.size = it.user ("size", properties, 1.0f),
	.lifetime = it.user ("lifetime", properties, 1.0f),
	.rate = it.user ("rate", properties, 1.0f),
	.speed = it.user ("speed", properties, 1.0f),
	.count = it.user ("count", properties, 1.0f),
	.color = it.user ("color", properties, glm::vec3 (1.0f)),
	.colorn = it.user ("colorn", properties, glm::vec3 (1.0f)),
	.hasColor = it.contains ("color"),
	.hasColorn = it.contains ("colorn"),
    };

    for (size_t i = 0; i < result.controlPoints.size (); i++) {
	const auto name = "controlpoint" + std::to_string (i);

	if (it.contains (name)) {
	    result.controlPoints[i] = it.user (name, properties, glm::vec3 (0.0f));
	}
    }

    return result;
}

CameraPathQueue ObjectParser::parseCameraPaths (const JSON& it, const Project& project) {
    CameraPathQueue result = { .random = it.optional<std::string> ("queuemode", "sequential") == "random",
			       .repeat = it.optional ("repeatsequence", false),
			       .disableAfterwards = it.optional ("disableaftercompletion", false) };

    const auto file = it.find ("path");
    if (file == it.end () || !file->is_string ()) {
	return result;
    }

    try {
	const auto data = Data::JSON::parseLenient (project.assetLocator->readString (file->get<std::string> ()));
	const auto paths = data.find ("paths");
	if (paths == data.end () || !paths->is_array ()) {
	    return result;
	}

	for (const auto& path : *paths) {
	    const auto options = path.find ("options");
	    const auto timeline = [&path, &options] (const char* name) {
		const auto keys = path.find (name);
		if (keys == path.end () || options == path.end ()) {
		    return AnimationTimeline {};
		}
		// the ones with a single number don't have the usual names for the parts
		JSON animation = keys->is_array () ? JSON { { "c0", *keys } } : *keys;
		if (!animation.is_object ()) {
		    return AnimationTimeline {};
		}
		animation["options"] = *options;
		return DynamicValueParser::parseAnimation (animation, glm::vec4 (0.0f));
	    };

	    CameraPath parsed = { .eye = timeline ("eye"),
				  .center = timeline ("center"),
				  .up = timeline ("up"),
				  .fov = timeline ("fov"),
				  .visible = path.optional ("visible", true) };
	    if (parsed.eye.channels.size () == 3 && parsed.center.channels.size () == 3
		&& parsed.up.channels.size () == 3) {
		result.paths.push_back (std::move (parsed));
	    }
	}
    } catch (const std::exception& e) {
	sLog.error ("Cannot read the paths of a camera: ", e.what ());
    }

    return result;
}

CameraObjectUniquePtr ObjectParser::parseCamera (const JSON& it, const Project& project, ObjectData base) {
    return std::make_unique<CameraObject> (
	std::move (base),
	CameraObjectData {
	    .zoom = it.user ("zoom", project.properties, 1.0f),
	    .fov = it.user ("fov", project.properties, 50.0f),
	    .paths = parseCameraPaths (it, project),
	}
    );
}

LightObjectUniquePtr
ObjectParser::parseLight (const JSON& it, const Project& project, ObjectData base, const LightType type) {
    const auto& properties = project.properties;
    // measured: these are the values of lights that don't have them
    return std::make_unique<LightObject> (
	std::move (base),
	LightObjectData {
	    .type = type,
	    .color = it.color ("color", properties, Builders::ColorBuilder::Black),
	    .intensity = it.user ("intensity", properties, 0.0f),
	    .radius = it.user ("radius", properties, 0.0f),
	    .exponent = it.user ("exponent", properties, 2.0f),
	    .innerCone = it.user ("innercone", properties, 0.0f),
	    .outerCone = it.user ("outercone", properties, 0.0f),
	    .controlPoint = it.user ("controlpoint", properties, glm::vec3 (0.0f)),
	    .castShadow = it.user ("castshadow", properties, false),
	    .cascadeDistances = { it.user ("cascadedistance0", properties, 3.0f),
				  it.user ("cascadedistance1", properties, 10.0f),
				  it.user ("cascadedistance2", properties, 100.0f) },
	    .castVolumetrics = it.user ("castvolumetrics", properties, false),
	    .density = it.user ("density", properties, 2.0f),
	    .volumetricsExponent = it.user ("volumetricsexponent", properties, 1.0f),
	}
    );
}

Model3DUniquePtr
ObjectParser::parseModel3D (const JSON& it, const Project& project, ObjectData base, const std::string& modelPath) {
    std::vector<char> data;
    try {
	const auto stream = project.assetLocator->read (modelPath);
	data.assign (std::istreambuf_iterator<char> (*stream), std::istreambuf_iterator<char> ());
    } catch (const std::exception& e) {
	sLog.error ("Cannot read model '", modelPath, "': ", e.what (), ", skipping object");
	return nullptr;
    }

    MdlvParseResult mesh;
    try {
	mesh = parseMdlv (data);
    } catch (const std::exception& e) {
	sLog.error ("Cannot read model '", modelPath, "': ", e.what (), ", skipping object");
	return nullptr;
    }

    PuppetModel skeleton;
    if (mesh.hasSkeleton) {
	skeleton = PuppetModel::parseSkeleton (data);
    }

    if (mesh.subMeshes.empty ()) {
	sLog.error ("No usable mesh found in model '", modelPath, "', skipping object");
	return nullptr;
    }

    std::vector<Model3DSubMesh> subMeshes;
    std::vector<MaterialPassUniquePtr> passes;
    subMeshes.reserve (mesh.subMeshes.size ());
    passes.reserve (mesh.subMeshes.size ());

    for (const auto& sub : mesh.subMeshes) {
	MaterialPassUniquePtr pass;

	try {
	    auto material = MaterialParser::load (project, sub.materialPath);
	    if (!material->passes.empty ()) {
		pass = std::move (material->passes.front ());
	    }
	} catch (const std::exception& e) {
	    sLog.error ("Cannot load material '", sub.materialPath, "' for model '", modelPath, "': ", e.what ());
	}

	if (pass == nullptr) {
	    // No usable material reference -- fall back to a plain untextured pass rather than
	    // dropping the sub-mesh entirely.
	    pass = std::make_unique<MaterialPass> (MaterialPass {
		.blending = BlendingMode_Normal,
		.cullmode = CullingMode_Disable,
		.depthtest = DepthtestMode_Enabled,
		.depthwrite = DepthwriteMode_Enabled,
		.shader = "genericimage4",
		.textures = { { 0, "util/white" } },
		.usertextures = {},
		.combos = {},
		.constants = {},
	    });
	}

	if (!sub.bones.empty () && !skeleton.bones.empty ()) {
	    pass->combos["SKINNING"] = 1;
	    pass->combos["BONECOUNT"] = static_cast<int> (skeleton.bones.size ());
	}
	// models need correct depth between their parts, unless the material says otherwise
	if (pass->depthtest == DepthtestMode_Unknown) {
	    pass->depthtest = DepthtestMode_Enabled;
	}
	if (pass->depthwrite == DepthwriteMode_Unknown) {
	    pass->depthwrite = DepthwriteMode_Enabled;
	}

	passes.push_back (std::move (pass));
	subMeshes.push_back (Model3DSubMesh {
	    .positions = sub.positions,
	    .normals = sub.normals,
	    .tangents = sub.tangents,
	    .uvs = sub.uvs,
	    .bones = sub.bones,
	    .boneWeights = sub.boneWeights,
	    .indices = sub.indices,
	});
    }

    const auto& animationLayers = it.optional ("animationlayers");
    auto material = std::make_unique<Material> (Material { .filename = modelPath, .passes = std::move (passes) });

    return std::make_unique<Model3D> (
	std::move (base),
	Model3DData {
	    .scale = it.user ("scale", project.properties, glm::vec3 (1.0f)),
	    .angles = it.user ("angles", project.properties, glm::vec3 (0.0f)),
	    .visible = it.user ("visible", project.properties, true),
	    .modelPath = modelPath,
	    .castShadow = it.user ("castshadow", project.properties, true),
	    .subMeshes = std::move (subMeshes),
	    .skeleton = std::move (skeleton),
	    .animationLayers = animationLayers.has_value () ? parseAnimationLayers (*animationLayers, project)
							    : std::vector<ImageAnimationLayerUniquePtr> {},
	    .material = std::move (material),
	}
    );
}
