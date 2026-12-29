#include "CLight.h"

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Render/Beams.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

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
    this->registerProperty ("castvolumetrics", *light.castVolumetrics->value);
    this->registerProperty ("density", *light.density->value);
    this->registerProperty ("volumetricsexponent", *light.volumetricsExponent->value);
}

void CLight::collect (Lights& lights) const {
    if (!this->isShown ()) {
	// older shaders count hidden ones too, see Lights::add
	if (this->m_light.type != LightType::Legacy) {
	    return;
	}
	lights.add ({ .type = LightType::Legacy });
	return;
    }

    lights.add (this->readState ());
}

LightState CLight::readState () const {
    return {
	.type = this->m_light.type,
	.world = this->worldMatrix (this->m_light),
	.color = this->m_light.color->value->getVec3 () * this->m_light.intensity->value->getFloat (),
	.radius = this->m_light.radius->value->getFloat (),
	.exponent = this->m_light.exponent->value->getFloat (),
	.innerCone = this->m_light.innerCone->value->getFloat (),
	.outerCone = this->m_light.outerCone->value->getFloat (),
	.controlPoint = this->m_light.controlPoint->value->getVec3 (),
	.castShadow = this->m_light.castShadow->value->getBool (),
	.cascadeDistances = { this->m_light.cascadeDistances[0]->value->getFloat (),
			      this->m_light.cascadeDistances[1]->value->getFloat (),
			      this->m_light.cascadeDistances[2]->value->getFloat () },
	.castVolumetrics = this->m_light.castVolumetrics->value->getBool (),
	.density = this->m_light.density->value->getFloat (),
	.volumetricsExponent = this->m_light.volumetricsExponent->value->getFloat (),
    };
}

bool CLight::isShown () const {
    return this->m_light.groupVisible->value->getBool () && this->ancestorsVisible (this->m_light);
}

void CLight::render () {
    if (!this->m_light.castVolumetrics->value->getBool () || !this->isShown ()) {
	return;
    }
    if (const auto light = this->readState (); Beams::isVisible (light)) {
	this->getScene ().drawBeams (light);
    }
}
