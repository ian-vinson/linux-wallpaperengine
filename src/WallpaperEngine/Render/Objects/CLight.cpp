#include "CLight.h"

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"

using namespace WallpaperEngine::Render::Objects;

CLight::CLight (Wallpapers::CScene& scene, const Data::Model::LightObject& light) :
    CObject (scene, light), ScriptableObject (scene, light), m_light (light) {
    this->registerProperty ("color", *light.color->value);
    this->registerProperty ("intensity", *light.intensity->value);
    this->registerProperty ("radius", *light.radius->value);
    this->registerProperty ("exponent", *light.exponent->value);
    this->registerProperty ("innercone", *light.innerCone->value);
    this->registerProperty ("outercone", *light.outerCone->value);
    this->registerProperty ("controlpoint", *light.controlPoint->value);
    this->registerProperty ("castshadow", *light.castShadow->value);
}

void CLight::collect (Lights& lights) const {
    if (!this->m_light.groupVisible->value->getBool () || !this->ancestorsVisible (this->m_light)) {
	// older shaders count hidden ones too, see Lights::add
	if (this->m_light.type != LightType::Legacy) {
	    return;
	}
	lights.add ({ .type = LightType::Legacy });
	return;
    }

    lights.add ({
	.type = this->m_light.type,
	.world = this->worldMatrix (this->m_light),
	.color = this->m_light.color->value->getVec3 () * this->m_light.intensity->value->getFloat (),
	.radius = this->m_light.radius->value->getFloat (),
	.exponent = this->m_light.exponent->value->getFloat (),
	.innerCone = this->m_light.innerCone->value->getFloat (),
	.outerCone = this->m_light.outerCone->value->getFloat (),
	.controlPoint = this->m_light.controlPoint->value->getVec3 (),
	.castShadow = this->m_light.castShadow->value->getBool (),
    });
}
