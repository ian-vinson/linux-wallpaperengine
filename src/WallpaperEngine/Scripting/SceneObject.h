#pragma once
#include "quickjs.h"

#include <span>

namespace WallpaperEngine::Data::Model {
struct SceneData;
struct UserSetting;
}

namespace WallpaperEngine::Render::Wallpapers {
class CScene;
}
namespace WallpaperEngine::Scripting {
class ScriptEngine;
class SceneObject {
public:
    /** A setting of the scene, by its name in scene.json */
    struct Setting {
	enum Kind { Boolean, Number, Color };

	const char* name;
	Kind kind;
	/** Whether scripts can use it through thisScene */
	bool exposed;
	const Data::Model::UserSetting& (*get) (const Data::Model::SceneData& scene);
    };

    static std::span<const Setting> getSettings ();

    SceneObject (ScriptEngine& engine, Render::Wallpapers::CScene& scene);
    ~SceneObject ();

    const Render::Wallpapers::CScene& getScene () const { return m_scene; }
    Render::Wallpapers::CScene& getMutableScene () const { return m_scene; }
    JSValue getInstance () const { return m_instance; }
    ScriptEngine& getEngine () const { return m_engine; }

private:
    Render::Wallpapers::CScene& m_scene;
    ScriptEngine& m_engine;

    JSClassID m_classId;
    JSClassDef m_definition;
    JSValue m_instance;
};
}