#include "CParticle.h"

#include "WallpaperEngine/Audio/AudioContext.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Data/Builders/ColorBuilder.h"
#include "WallpaperEngine/Data/Model/Property.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Maths.h"
#include "WallpaperEngine/Render/Utils/NoiseUtils.h"

#include <GL/glew.h>
#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <limits>
#include <ranges>
#include <unordered_map>

extern float g_Time;

using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Render::Utils;
using namespace WallpaperEngine::Data::Model;

float WallpaperEngine::Render::Objects::sequencePart (const unsigned int index, const float count, const bool mirror) {
    if (count <= 0.0f) {
	return 0.0f;
    }

    const float part = static_cast<float> (index) / count;

    if (mirror) {
	const float back = std::fmod (part, 2.0f);

	return back > 1.0f ? 2.0f - back : back;
    }

    // the end belongs to the sequence too
    return part > 1.0f ? part - (std::ceil (part) - 1.0f) : part;
}

RingPlace WallpaperEngine::Render::Objects::placeOnRing (
    const glm::vec3& from, const glm::vec3& axis, const float turn, const glm::vec3& speed
) {
    const float length = glm::length (axis);
    const glm::vec3 direction = length > 0.0f ? axis / length : glm::vec3 (0.0f, 0.0f, 1.0f);
    // it starts as far from +z as it can, and at the top when that's the axis
    glm::vec3 start = direction * direction.z - glm::vec3 (0.0f, 0.0f, 1.0f);
    glm::vec3 side = glm::cross (direction, glm::vec3 (0.0f, 0.0f, 1.0f));

    if (glm::length (side) > 0.0001f) {
	start = glm::normalize (start);
	side = glm::normalize (side);
    } else {
	start = glm::vec3 (0.0f, 1.0f, 0.0f);
	side = glm::vec3 (1.0f, 0.0f, 0.0f);
    }

    const float angle = turn * glm::two_pi<float> ();
    const glm::vec3 outwards = start * std::cos (angle) + side * std::sin (angle);
    const glm::vec3 around = side * std::cos (angle) - start * std::sin (angle);
    // what's along the axis stays, the rest is how far from it the ring is
    const glm::vec3 along = direction * glm::dot (from, direction);

    return { .position = along + outwards * glm::length (from - along),
	     .velocity = around * speed.x + outwards * speed.y + direction * speed.z };
}

CParticle::CParticle (
    Wallpapers::CScene& scene, const Particle& particle, CParticle* parent, const ParticleChild* child
) :
    CObject (scene, particle), CRenderable (scene, particle, *particle.material->material),
    ScriptableObject (scene, particle), m_particle (particle), m_parent (parent), m_child (child),
    m_override (parent != nullptr ? parent->m_override : particle.instanceOverride) {
    this->registerProperty ("scale", *particle.scale->value);
    this->registerProperty ("angles", *particle.angles->value);
    this->registerProperty ("visible", *particle.visible->value);

    if (parent == nullptr) {
	this->registerProperty ("instance alpha", *m_override.alpha->value);
	this->registerProperty ("instance size", *m_override.size->value);
	this->registerProperty ("instance count", *m_override.count->value);
	this->registerProperty ("instance speed", *m_override.speed->value);
	this->registerProperty ("instance lifetime", *m_override.lifetime->value);
	this->registerProperty ("instance rate", *m_override.rate->value);
	this->registerProperty ("instance colorn", *m_override.colorn->value);

	for (size_t i = 0; i < m_override.controlPoints.size (); i++) {
	    if (m_override.controlPoints[i] != nullptr) {
		this->registerProperty ("instance controlpoint" + std::to_string (i), *m_override.controlPoints[i]->value);
	    }
	}
    }

    for (const auto& point : particle.controlPoints) {
	if (point.id >= 0 && point.id < static_cast<int> (m_controlPoints.size ())) {
	    m_controlPoints[point.id].offset = point.offset;
	    m_controlPoints[point.id].linkMouse = (point.flags & 1) != 0;
	    m_controlPoints[point.id].worldSpace = (point.flags & 2) != 0;
	}
    }
    this->overridePoints ();

    this->detectTexture ();
    // Initialize random number generator with time-based seed
    std::random_device rd;
    m_rng.seed (rd ());

    // Read renderer configuration early to determine rendering mode
    if (!m_particle.renderers.empty ()) {
	const auto& renderer = m_particle.renderers[0];
	if (renderer.name == "rope" || renderer.name == "ropetrail") {
	    // Both rope and ropetrail use genericropeparticle shader
	    m_useRopeRenderer = true;
	    m_ropeSubdivision = std::max (0, static_cast<int> (renderer.subdivision));
	    m_ropeUVScale = renderer.uvScale;
	    m_ropeUVScrolling = renderer.uvScrolling;
	    m_ropeUVSmoothing = renderer.uvSmoothing;

	    if (renderer.name == "ropetrail") {
		m_useTrailRenderer = true;
		m_trailLength = renderer.length;
		m_ropeSegments = std::max (2, static_cast<int> (renderer.segments));
	    }
	} else if (renderer.name == "spritetrail") {
	    // spritetrail uses genericparticle with TRAILRENDERER combo
	    m_useTrailRenderer = true;
	    m_trailLength = renderer.length;
	    m_trailMaxLength = renderer.maxLength;
	    m_trailMinLength = renderer.minLength;
	}
    }

    // Use wallpaper's specified count, or default if maxCount is 0
    // The count of the layer changes how fast they appear, not how many there can be
    m_maxParticles = (particle.maxCount > 0) ? particle.maxCount : DEFAULT_MAX_PARTICLES;
}

CParticle::~CParticle () {
    delete m_pass;

    if (m_vao != 0) {
	glDeleteVertexArrays (1, &m_vao);
    }
    if (m_vbo != 0) {
	glDeleteBuffers (1, &m_vbo);
    }
    if (m_ebo != 0) {
	glDeleteBuffers (1, &m_ebo);
    }

    m_vertices.clear ();
    m_indices.clear ();
}

void CParticle::setup () {
    if (m_initialized) {
	return;
    }

    // Convert origin from screen space to centered space
    // Projection uses ortho(-width/2, width/2, -height/2, height/2)
    // but particle origins are in screen space where (0,0) is top-left
    this->updateModelMatrix ();

    // Load particle material constants
    if (m_particle.material && m_particle.material->material && !m_particle.material->material->passes.empty ()) {
	auto& firstPass = *m_particle.material->material->passes.begin ();

	// Read overbright constant (brightness multiplier for additive particles)
	auto overbrightIt = firstPass->constants.find ("ui_editor_properties_overbright");
	if (overbrightIt != firstPass->constants.end ()) {
	    m_overbright = overbrightIt->second->value->getFloat ();
	}
    }

    // Texture is resolved by CRenderable base class; read spritesheet data.
    // TextureParser computes spritesheet grid from TEXS frame data (animated textures)
    // or .tex-json metadata (static textures). For GIF-style animated textures (separate
    // GL texture per frame), the parser returns 0 cols/rows since a 1x1 grid can't hold
    // all frames — so no SPRITESHEET mode is needed (frame switching happens via texture ID).
    if (const auto texture = getTexture ()) {
	m_spritesheetCols = static_cast<int> (texture->getSpritesheetCols ());
	m_spritesheetRows = static_cast<int> (texture->getSpritesheetRows ());
	m_spritesheetFrames = static_cast<int> (texture->getSpritesheetFrames ());
    }

    setupEmitters ();
    setupInitializers ();
    setupOperators ();
    setupPass ();

    // those that follow the mouse get their place when time passes
    for (auto& point : m_controlPoints) {
	this->placePoint (point);
    }

    for (const auto& emitter : m_particle.emitters) {
	m_lastEmission = std::max (
	    m_lastEmission,
	    emitter.rate > 0.0f && emitter.duration <= 0.0f ? std::numeric_limits<float>::infinity ()
							     : emitter.delay + std::max (0.0f, emitter.duration)
	);
    }

    // particles that don't get a color start with the one of their first color change
    for (const auto& op : m_particle.operators) {
	if (op->is<ColorChangeOperator> ()) {
	    m_firstColor = op->as<ColorChangeOperator> ()->startValue->value->getVec3 ();
	    break;
	}
    }

    for (const auto& child : m_particle.children) {
	if (child.particle == nullptr || child.particle->material == nullptr
	    || child.particle->material->material == nullptr) {
	    sLog.error ("Particle system has a child without a valid material, skipping: ", child.name);
	    continue;
	}
	m_children.push_back (std::make_unique<CParticle> (getScene (), *child.particle, this, &child));
	m_children.back ()->setup ();
    }
    if (m_parent == nullptr) {
	m_created.push_back ({ 0, 0, glm::vec3 (0.0f) });
    }

    m_initialized = true;
}

void CParticle::render () {
    // Always advance, regardless of visibility/initialization — matches the old global-clock
    // behavior, which never depended on either.
    this->advanceAnimationTime ();

    if (!m_initialized || !m_particle.visible->value->getBool () || !this->ancestorsVisible (m_particle)) {
	return;
    }

    // Initialize time on first render to avoid huge dt spike
    this->start ();

    // Update particles
    float dt = g_Time - static_cast<float> (m_time);
    m_time = g_Time;

    if (dt > 0.0f) {
	// Cap dt to prevent simulation instability
	// Also provides more consistent behavior across different FPS
	dt = std::min (dt, 0.1f);
	// the rate of the layer is how fast time passes for all of it
	update (dt * std::max (0.0f, m_override.rate->value->getFloat ()));
    }

    this->renderParticles ();
}

void CParticle::renderParticles () {
    if (m_pass != nullptr) {
	this->updateMatrices ();
	m_vertices.clear ();
	m_indices.clear ();

	if (m_parent == nullptr) {
	    this->appendParticles ();
	} else {
	    this->advanceAnimationTime ();
	    for (auto& copy : m_copies) {
		this->exchange (copy);
		this->appendParticles ();
		this->exchange (copy);
	    }
	}

	this->drawVertices ();
    }

    for (const auto& child : m_children) {
	child->renderParticles ();
    }
}

void CParticle::appendParticles () {
    if (m_useRopeRenderer && m_useTrailRenderer) {
	this->appendTrails ();
    } else if (m_useRopeRenderer) {
	this->appendRope ();
    } else {
	this->appendSprites ();
    }
}

void CParticle::start () {
    if (!m_started && m_initialized) {
	m_started = true;
	m_time = g_Time;
	this->simulateStart ();
    }
}

void CParticle::simulateStart () {
    float remaining = m_particle.startTime;

    if (remaining <= 0.0f) {
	return;
    }

    // some ask for minutes. Whatever died before the picture appears doesn't have to be calculated
    float longest = 0.0f, begin = 0.0f;
    for (const auto& initializer : m_particle.initializers) {
	if (initializer->is<LifetimeRandomInitializer> ()) {
	    const auto& lifetime = *initializer->as<LifetimeRandomInitializer> ();
	    longest = std::max (
		{ longest, lifetime.min->value->getFloat (), lifetime.max->value->getFloat () }
	    );
	}
    }
    longest = std::max (1.0f, longest) * std::max (1.0f, m_override.lifetime->value->getFloat ());
    for (const auto& emitter : m_particle.emitters) {
	begin = std::max (
	    begin, emitter.delay + emitter.duration + emitter.maxPeriodicDelay + emitter.maxPeriodicDuration
	);
    }
    remaining = std::min (remaining, begin + 2.0f * longest);

    const float step = std::clamp (remaining / 600.0f, 1.0f / 30.0f, 0.1f);
    for (; remaining > 0.0f; remaining -= step) {
	this->simulate (std::min (step, remaining));
    }

    // nothing of this is an event for the children
    m_born.clear ();
    m_died.clear ();
}

bool CParticle::hasLayerColor () const {
    // scripts and timelines can give it one later
    return m_override.hasColorn || m_override.hasColor || m_override.colorn->value->getVec3 () != glm::vec3 (1.0f);
}

glm::vec3 CParticle::layerColor () const {
    return m_override.hasColor && !m_override.hasColorn ? m_override.color->value->getVec3 () / 255.0f
							  : m_override.colorn->value->getVec3 ();
}

glm::vec3 CParticle::spawnColor () const {
    if (!this->hasLayerColor ()) {
	return glm::vec3 (1.0f);
    }

    return this->layerColor ();
}

void CParticle::update (float dt) {
    this->updateModelMatrix ();
    this->simulate (dt);
    this->updateChildren (dt);
}

void CParticle::updateChildren (const float dt) {
    for (const auto& child : m_children) {
	child->updateChild (dt);
    }

    m_born.clear ();
    m_died.clear ();
    m_created.clear ();
}

glm::vec3 CParticle::fromParent (const glm::vec3& place) const {
    // zero sizes can't be undone, but don't show anything either
    const glm::mat3 shape = glm::mat3 (glm::inverse (m_parent->m_modelMatrix) * m_modelMatrix);
    return std::abs (glm::determinant (shape)) > 1e-12f ? glm::inverse (shape) * place : glm::vec3 (0.0f);
}

void CParticle::exchange (ParticleSystemCopy& copy) {
    std::swap (m_particles, copy.particles);
    std::swap (m_particleCount, copy.count);
    std::swap (m_emitters, copy.emitters);
    std::swap (m_clock, copy.clock);
    std::swap (m_offset, copy.offset);
    std::swap (m_emitting, copy.emitting);
    std::swap (m_copy, copy.id);
}

void CParticle::addCopy (const uint64_t particle, const uint64_t parentCopy, const glm::vec3& place) {
    const auto others = std::ranges::count (m_copies, parentCopy, &ParticleSystemCopy::parentCopy);

    if (m_child->type != "static"
	&& (others >= m_child->maxCount
	    || WallpaperEngine::Maths::randomFloat (m_rng, 0.0f, 1.0f) > m_child->probability)) {
	return;
    }

    auto& copy = m_copies.emplace_back (ParticleSystemCopy {
	.emitters = m_emitters,
	.offset = this->fromParent (place),
	.id = ++m_lastId,
	.particle = particle,
	.parentCopy = parentCopy,
    });
    m_created.push_back ({ copy.id, copy.id, copy.offset });

    if (m_particle.startTime > 0.0f) {
	// the events of the other copies have to stay
	std::vector<Event> born, died;
	std::swap (born, m_born);
	std::swap (died, m_died);
	this->exchange (copy);
	this->simulateStart ();
	this->exchange (copy);
	std::swap (born, m_born);
	std::swap (died, m_died);
    }
}

void CParticle::moveCopy (ParticleSystemCopy& copy, const glm::vec3& place) const {
    const glm::vec3 offset = this->fromParent (place);
    const glm::vec3 moved = offset - copy.offset;
    copy.offset = offset;

    // particles in world space stay where they are
    if ((m_particle.flags & 1) != 0) {
	for (uint32_t i = 0; i < copy.count; i++) {
	    copy.particles[i].position -= moved;
	    for (auto& earlier : copy.particles[i].trail) {
		earlier -= moved;
	    }
	}
    }
}

void CParticle::updateChild (const float dt) {
    this->updateModelMatrix ();

    const bool follow = m_child->type == "eventfollow";

    if (follow || m_child->type == "eventspawn" || m_child->type == "eventdeath") {
	for (const auto& event : m_child->type == "eventdeath" ? m_parent->m_died : m_parent->m_born) {
	    this->addCopy (event.particle, event.copy, event.place);
	}
    } else {
	for (const auto& event : m_parent->m_created) {
	    this->addCopy (0, event.copy, event.place);
	}
    }

    if (follow && !m_copies.empty ()) {
	std::unordered_map<uint64_t, glm::vec3> places;
	const auto collect = [&places] (const std::vector<ParticleInstance>& particles, uint32_t count, glm::vec3 offset) {
	    for (uint32_t i = 0; i < count; i++) {
		places.emplace (particles[i].id, particles[i].position + offset);
	    }
	};
	collect (m_parent->m_particles, m_parent->m_particleCount, m_parent->m_offset);
	for (const auto& copy : m_parent->m_copies) {
	    collect (copy.particles, copy.count, copy.offset);
	}

	for (auto& copy : m_copies) {
	    if (const auto place = places.find (copy.particle); place != places.end ()) {
		this->moveCopy (copy, place->second);
	    } else {
		copy.emitting = false;
	    }
	}
    } else if (m_parent->m_parent != nullptr && m_child->type == "static") {
	for (auto& copy : m_copies) {
	    const auto parent = std::ranges::find (m_parent->m_copies, copy.parentCopy, &ParticleSystemCopy::id);
	    if (parent != m_parent->m_copies.end ()) {
		this->moveCopy (copy, parent->offset);
		copy.emitting = parent->emitting;
	    } else {
		copy.emitting = false;
	    }
	}
    }

    for (auto& copy : m_copies) {
	this->exchange (copy);
	this->simulate (dt);
	this->exchange (copy);
    }

    this->updateChildren (dt);

    // make room for new ones. The time is a bit longer, so that the last particles really came
    std::erase_if (m_copies, [this] (const ParticleSystemCopy& copy) {
	return copy.count == 0 && (!copy.emitting || copy.clock > m_lastEmission + 0.5f);
    });
}

bool CParticle::isPaused () const { return m_parent != nullptr ? m_parent->isPaused () : m_paused; }

void CParticle::removeParticles () {
    m_particleCount = 0;
    for (auto& copy : m_copies) {
	copy.count = 0;
	// they start over like the system they belong to
	copy.emitters = m_emitters;
    }
    for (const auto& child : m_children) {
	child->removeParticles ();
    }
}

void CParticle::play () {
    if (m_stopped) {
	m_emitters.clear ();
	this->setupEmitters ();
	m_clock = 0.0;
    }
    m_paused = m_stopped = false;
}

void CParticle::pause () { m_paused = true; }

void CParticle::stop () {
    m_paused = m_stopped = true;
    m_requested = 0;
    this->removeParticles ();
}

bool CParticle::isPlaying () const { return m_particleCount > 0 || (!m_paused && m_clock <= m_lastEmission); }

void CParticle::emitParticles (const uint32_t count) { m_requested += count; }

const ParticleInstanceOverride& CParticle::getInstance () const { return m_override; }

const glm::vec3& CParticle::getPointOffset (const int point) const { return m_controlPoints[point].offset; }

void CParticle::setPointOffset (const int point, const glm::vec3& offset) {
    m_controlPoints[point].offset = offset;

    if (m_parent == nullptr && m_override.controlPoints[point] != nullptr) {
	m_override.controlPoints[point]->value->update (offset, DynamicValue::UpdateSource::Script);
    }

    this->placePoint (m_controlPoints[point]);
}

void CParticle::overridePoints () {
    // the systems inside keep their own
    if (m_parent != nullptr) {
	return;
    }

    for (size_t i = 0; i < m_override.controlPoints.size (); i++) {
	if (m_override.controlPoints[i] == nullptr) {
	    continue;
	}

	if (const glm::vec3 offset = m_override.controlPoints[i]->value->getVec3 (); offset != m_controlPoints[i].offset) {
	    m_controlPoints[i].offset = offset;
	    this->placePoint (m_controlPoints[i]);
	}
    }
}

void CParticle::placePoint (ControlPointData& point) const {
    if (point.linkMouse) {
	return;
    }

    // wallpapers count upwards, particles have their y axis downwards
    const glm::vec3 down (1.0f, -1.0f, 1.0f);

    if (!point.worldSpace) {
	point.position = point.offset * down;
	return;
    }

    // a place in the scene, wherever the layer is and however it's turned
    const auto& camera = getScene ().getCamera ();
    const glm::vec3 place = camera.isOrthogonal ()
	? point.offset * down + glm::vec3 (camera.getWidth () / -2.0f, camera.getHeight () / 2.0f, 0.0f)
	: point.offset;

    point.position = glm::vec3 (m_modelMatrixInverse * glm::vec4 (place, 1.0f)) - m_offset;
}

void CParticle::updateControlPoints () {
    this->overridePoints ();

    const auto screenWidth = static_cast<float> (getScene ().getWidth ());
    const auto screenHeight = static_cast<float> (getScene ().getHeight ());
    const glm::vec2* mousePos = getScene ().getMousePositionNormalized ();

    for (auto& cp : m_controlPoints) {
	if (cp.linkMouse && mousePos != nullptr) {
	    // Convert mouse position from normalized [0,1] to centered screen space
	    glm::vec3 position;
	    position.x = (mousePos->x * screenWidth) - (screenWidth / 2.0f);
	    position.y = (screenHeight / 2.0f) - (mousePos->y * screenHeight);
	    position.z = 0.0f;

	    // the offset of a point that follows the mouse has no effect
	    // Convert to particle local space to prevent double transformation by model matrix
	    // Both world-space and local-space CPs are handled the same way now
	    cp.position = glm::vec3 (m_modelMatrixInverse * glm::vec4 (position, 1.0f)) - m_offset;
	} else if (cp.worldSpace) {
	    // The layer can move, and so can everything it belongs to
	    this->placePoint (cp);
	}
    }
}

void CParticle::simulate (const float dt) {
    m_clock += dt;

    this->updateControlPoints ();

    // measured: others can take the place of the ones that are gone now without a frame in between
    this->removeDead (dt);

    const uint32_t before = m_particleCount;

    // Emit particles
    if (m_emitting && !this->isPaused ()) {
	for (auto& emitter : m_emitters) {
	    emitter (m_particles, m_particleCount, dt);
	}
    }
    if (m_requested > 0 && !m_emitters.empty ()) {
	m_emitters.front () (m_particles, m_particleCount, 0.0f);
	m_requested = 0;
    }

    if (!m_children.empty ()) {
	for (uint32_t i = before; i < m_particleCount; i++) {
	    m_born.push_back ({ m_particles[i].id, m_copy, m_particles[i].position + m_offset });
	}
    }

    // A trail starts where the particle appeared, before it moves
    if (m_useRopeRenderer && m_useTrailRenderer) {
	for (uint32_t i = 0; i < m_particleCount; i++) {
	    if (m_particles[i].trail.empty ()) {
		m_particles[i].trail.push_back (m_particles[i].position);
		m_particles[i].trailTime = 0.0f;
	    }
	}
    }

    // Update particle age
    for (uint32_t i = 0; i < m_particleCount; i++) {
	m_particles[i].age += dt;
    }

    // Apply operators to living particles (including alphafade)
    for (uint32_t i = 0; i < m_particleCount; i++) {
	m_particles[i].color = m_particles[i].initial.color;
    }
    for (auto& op : m_operators) {
	op (m_particles, m_particleCount, m_controlPoints, static_cast<float> (m_clock), dt);
    }

    if (m_useRopeRenderer && m_useTrailRenderer) {
	this->updateTrails (dt);
    }

    // Update animation frames
    for (uint32_t i = 0; i < m_particleCount; i++) {
	auto& p = m_particles[i];

	if (m_spritesheetFrames > 0) {
	    if (m_particle.animationMode == "randomframe") {
		if (p.frame < 0.0f) {
		    std::uniform_int_distribution<int> dist (0, m_spritesheetFrames - 1);
		    p.frame = static_cast<float> (dist (m_rng));
		}
	    } else {
		// measured: the pictures always go with the lifetime of the particle, whatever their own times are, and
		// "once" is the same as "sequence"
		const auto frames = static_cast<float> (m_spritesheetFrames);
		p.frame = std::fmod (p.getLifetimePos () * frames * m_particle.sequenceMultiplier, frames);
	    }
	}
    }

    this->removeDead (0.0f);
}

void CParticle::removeDead (const float ahead) {
    // Remove dead particles with order-preserving compaction.
    // Particles only die from natural lifetime expiry (age >= lifetime).
    // We never kill based on size — particles may fade in/out with oscillating size.
    // Compaction preserves spawn order so array index 0 is always the oldest particle.
    uint32_t writeIdx = 0;
    for (uint32_t readIdx = 0; readIdx < m_particleCount; readIdx++) {
	if (m_particles[readIdx].isAlive (ahead)) {
	    if (writeIdx != readIdx) {
		m_particles[writeIdx] = std::move (m_particles[readIdx]);
	    }
	    writeIdx++;
	} else if (!m_children.empty ()) {
	    m_died.push_back ({ m_particles[readIdx].id, m_copy, m_particles[readIdx].position + m_offset });
	}
    }
    m_particleCount = writeIdx;
}

const Particle& CParticle::getParticle () const { return m_particle; }

const float& CParticle::getBrightness () const { return m_overbright; }

const float& CParticle::getUserAlpha () const { return m_override.alpha->value->getFloat (); }

const float& CParticle::getAlpha () const { return m_override.alpha->value->getFloat (); }

const glm::vec3& CParticle::getColor () const {
    static const glm::vec3 defaultColor (1.0f);
    if (m_override.color && m_override.color->value) {
	return m_override.color->value->getVec3 ();
    }
    return defaultColor;
}

glm::vec4 CParticle::getColor4 () const {
    if (m_override.color && m_override.color->value) {
	return m_override.color->value->getVec4 ();
    }
    return glm::vec4 (1.0f);
}

const glm::vec3& CParticle::getCompositeColor () const { return getColor (); }

// ========== EMITTERS ==========

float CParticle::getSoundFactor (const SoundResponse& response) const {
    return soundFactor (response, this->getScene ().getAudioContext ().getRecorder ().bands);
}

void CParticle::setupEmitters () {
    for (const auto& emitter : m_particle.emitters) {
	EmitterFunc func;

	if (emitter.name == "boxrandom") {
	    func = createBoxEmitter (emitter);
	} else if (emitter.name == "sphererandom") {
	    func = createSphereEmitter (emitter);
	} else {
	    sLog.out ("Unknown emitter type: ", emitter.name);
	    continue;
	}

	if (func) {
	    m_emitters.push_back (std::move (func));
	}
    }
}

float WallpaperEngine::Render::Objects::soundFactor (const SoundResponse& response, const Audio::Bands& bands) {
    if (response.mode == 0) {
	return 1.0f;
    }

    // they can be the wrong way around
    const int first = std::clamp (std::min (response.first, response.last), 0, 15);
    const int last = std::clamp (std::max (response.first, response.last), 0, 15);
    float value = 0.0f;

    for (int i = first; i <= last; i++) {
	switch (response.mode) {
	    case 1:
		value = std::max (value, bands.left16[i]);
		break;
	    case 2:
		value = std::max (value, bands.right16[i]);
		break;
	    case 3:
		value = std::max (value, (bands.left16[i] + bands.right16[i]) / 2.0f);
		break;
	    default:
		return 0.0f;
	}
    }

    const float range = response.bounds.y - response.bounds.x;
    const float part
	= range == 0.0f ? (value >= response.bounds.x ? 1.0f : 0.0f) : (value - response.bounds.x) / range;

    return std::pow (glm::smoothstep (0.0f, 1.0f, part), response.exponent);
}

uint32_t
EmissionTimer::advance (std::mt19937& rng, const float dt, const float countFactor, const float rateFactor) {
    // Handle delay
    if (this->delay > 0.0f) {
	this->delay -= dt;
	return 0;
    }

    // Handle duration
    if (this->emitter.duration > 0.0f) {
	this->running += dt;
	if (this->running >= this->emitter.duration) {
	    return 0;
	}
    }

    // Handle random periodic emission
    if ((this->emitter.flags & 4) != 0) {
	this->periodic += dt;

	if (!this->emitting) {
	    if (this->periodic < this->periodicDelay) {
		return 0;
	    }
	    this->emitting = true;
	    this->periodic = 0.0f;
	    this->periodicDuration = WallpaperEngine::Maths::randomFloat (
		rng, this->emitter.minPeriodicDuration, this->emitter.maxPeriodicDuration
	    );
	} else if (this->periodic >= this->periodicDuration) {
	    this->emitting = false;
	    this->periodic = 0.0f;
	    this->periodicDelay = WallpaperEngine::Maths::randomFloat (
		rng, this->emitter.minPeriodicDelay, this->emitter.maxPeriodicDelay
	    );
	    return 0;
	}
    }

    uint32_t amount = 0;

    // Rate-based emission with optional cap at 1 per frame
    if (this->emitter.rate > 0.0f) {
	this->due += dt * this->emitter.rate * countFactor * rateFactor;
	amount = static_cast<uint32_t> (std::max (0.0f, this->due));
	this->due -= static_cast<float> (amount);
	// limitOnePerFrame (flags bit 1): cap at 1 to prevent rope artifacts
	if ((this->emitter.flags & 2) != 0) {
	    amount = std::min (amount, 1u);
	}
    }

    // All at once, and the next ones wait until this many would have appeared
    if (!this->burst) {
	this->burst = true;
	this->due -= static_cast<float> (this->emitter.instantaneous);
	amount += this->emitter.instantaneous;
    }

    return amount;
}

EmitterFunc CParticle::createBoxEmitter (const ParticleEmitter& emitter) {
    DynamicValue* countOverride = m_override.count->value.get ();

    glm::vec3 transformedEmitterOrigin = emitter.origin;
    transformedEmitterOrigin.y = -transformedEmitterOrigin.y;

    const int controlPointIndex = emitter.controlPoint;

    glm::vec3 flippedDirections = emitter.directions;
    flippedDirections.y = -flippedDirections.y;

    return
	[this, emitter, transformedEmitterOrigin, controlPointIndex, countOverride, flippedDirections,
	 timer = EmissionTimer (emitter)] (std::vector<ParticleInstance>& particles, uint32_t& count, float dt) mutable {
	    if (count >= m_maxParticles) {
		return;
	    }

	    const uint32_t toEmit
		= m_requested > 0 && dt == 0.0f ? m_requested : timer.advance (m_rng, dt, countOverride->getFloat (), this->getSoundFactor (emitter.sound));

	    // Emit particles
	    for (uint32_t i = 0; i < toEmit && count < m_maxParticles; i++) {
		if (count == particles.size ()) {
		    particles.emplace_back ();
		}
		auto& p = particles[count];

		glm::vec3 spawnOrigin = transformedEmitterOrigin;
		if (controlPointIndex >= 0 && controlPointIndex < static_cast<int> (m_controlPoints.size ())) {
		    spawnOrigin += m_controlPoints[controlPointIndex].position;
		}

		// Generate random position within box volume centered on origin
		// This creates a centered box (or hollow box if distanceMin > 0)
		glm::vec3 randomPos;
		for (int axis = 0; axis < 3; axis++) {
		    float minDist = emitter.distanceMin[axis];
		    float maxDist = emitter.distanceMax[axis];
		    // Generate value in [minDist, maxDist]
		    float dist = WallpaperEngine::Maths::randomFloat (m_rng, minDist, maxDist);
		    // Randomly flip sign to center the distribution
		    if (WallpaperEngine::Maths::randomFloat (m_rng, 0.0f, 1.0f) < 0.5f) {
			dist = -dist;
		    }
		    randomPos[axis] = dist;
		}
		randomPos *= flippedDirections;

		p.position = spawnOrigin + randomPos;

		// Emitter does not set velocity - initializers handle that
		p.velocity = glm::vec3 (0.0f);
		p.acceleration = glm::vec3 (0.0f);
		p.rotation = glm::vec3 (0.0f);
		p.angularVelocity = glm::vec3 (0.0f);
		p.angularAcceleration = glm::vec3 (0.0f);

		p.color = this->spawnColor ();
		p.ownColor = m_firstColor;
		p.alpha = 1.0f * m_override.alpha->value->getFloat ();
		p.size = 20.0f * m_override.size->value->getFloat ();
		p.lifetime = 1.0f * m_override.lifetime->value->getFloat ();
		p.age = 0.0f;
		p.alive = true;
		p.frame = -1.0f;

		p.initial.color = p.color;
		p.initial.alpha = p.alpha;
		p.initial.size = p.size;
		p.initial.lifetime = p.lifetime;

		// Reset oscillator state for reused particles
		p.oscillateAlpha = {};
		p.oscillateSize = {};
		p.oscillatePosition = {};
		p.trail.clear ();
		p.id = ++m_lastId;

		// Apply initializers
		for (auto& init : m_initializers) {
		    init (p);
		}

		count++;
	    }
	};
}

EmitterFunc CParticle::createSphereEmitter (const ParticleEmitter& emitter) {
    DynamicValue* countOverride = m_override.count->value.get ();
    float lifetime = 1.0f * m_override.lifetime->value->getFloat ();

    // Convert emitter origin from screen space (Y down) to centered space (Y up)
    glm::vec3 transformedEmitterOrigin = emitter.origin;
    transformedEmitterOrigin.y = -transformedEmitterOrigin.y;

    const int controlPointIndex = emitter.controlPoint;

    return [this, emitter, transformedEmitterOrigin, controlPointIndex, countOverride, lifetime,
	    timer = EmissionTimer (emitter)] (
	       std::vector<ParticleInstance>& particles, uint32_t& count, float dt
	   ) mutable {
	if (count >= m_maxParticles) {
	    return;
	}

	const uint32_t toEmit
		= m_requested > 0 && dt == 0.0f ? m_requested : timer.advance (m_rng, dt, countOverride->getFloat (), this->getSoundFactor (emitter.sound));

	for (uint32_t i = 0; i < toEmit && count < m_maxParticles; i++) {
	    if (count == particles.size ()) {
	        particles.emplace_back ();
	    }
	    auto& p = particles[count];

	    // Determine spawn origin (control point or emitter origin)
	    glm::vec3 spawnOrigin = transformedEmitterOrigin;
	    if (controlPointIndex >= 0 && controlPointIndex < static_cast<int> (m_controlPoints.size ())) {
		spawnOrigin += m_controlPoints[controlPointIndex].position;
	    }

	    // Spawn at random position on ellipsoid surface
	    glm::vec3 randomPos;

	    // Orthographic particles (flags & 4 == 0): use 2D disk distribution in X/Y plane
	    // Perspective particles (flags & 4 != 0) and everything in 3D scenes: use 3D spherical shell distribution
	    if ((m_particle.flags & 4) == 0 && getScene ().getCamera ().isOrthogonal ()) {
		// 2D disk distribution with random Z offset
		float angle = WallpaperEngine::Maths::randomFloat (m_rng, 0.0f, glm::two_pi<float> ());
		float minRadius = emitter.distanceMin.x;
		float maxRadius = emitter.distanceMax.x;

		// Use sqrt for uniform area distribution in annulus
		float minRadiusSq = minRadius * minRadius;
		float maxRadiusSq = maxRadius * maxRadius;
		float radiusXY = std::sqrt (WallpaperEngine::Maths::randomFloat (m_rng, minRadiusSq, maxRadiusSq));

		randomPos = glm::vec3 (
		    radiusXY * std::cos (angle), radiusXY * std::sin (angle),
		    WallpaperEngine::Maths::randomFloat (m_rng, -maxRadius, maxRadius)
		);

		randomPos *= emitter.directions;
	    } else {
		// 3D spherical shell distribution
		float theta = WallpaperEngine::Maths::randomFloat (m_rng, 0.0f, glm::two_pi<float> ());
		float cosTheta = WallpaperEngine::Maths::randomFloat (m_rng, -1.0f, 1.0f);
		float sinTheta = std::sqrt (1.0f - cosTheta * cosTheta);

		randomPos = glm::vec3 (sinTheta * std::cos (theta), sinTheta * std::sin (theta), cosTheta);

		// Use cubic root for uniform volume distribution
		float minRadius = emitter.distanceMin.x;
		float maxRadius = emitter.distanceMax.x;
		float minRadiusCubed = minRadius * minRadius * minRadius;
		float maxRadiusCubed = maxRadius * maxRadius * maxRadius;
		float radius = std::cbrt (WallpaperEngine::Maths::randomFloat (m_rng, minRadiusCubed, maxRadiusCubed));

		randomPos *= radius;
		randomPos *= emitter.directions;
	    }

	    // Apply sign property to force positive/negative values per axis
	    // 0 = both, 1 = positive only, -1 = negative only
	    for (int i = 0; i < 3; i++) {
		if (emitter.sign[i] == 1) {
		    randomPos[i] = std::abs (randomPos[i]); // Force positive
		} else if (emitter.sign[i] == -1) {
		    randomPos[i] = -std::abs (randomPos[i]); // Force negative
		}
		// If sign[i] == 0, leave as-is (both positive and negative possible)
	    }
	    p.position = spawnOrigin + randomPos;

	    // Set velocity only if emitter specifies speed (otherwise use initializers)
	    if (emitter.speedMax > 0.0f || emitter.speedMin != 0.0f) {
		// Velocity pointing outward from ellipsoid (randomPos already includes directions scaling)
		glm::vec3 direction
		    = glm::length (randomPos) > 0.0f ? glm::normalize (randomPos) : glm::vec3 (0.0f, 1.0f, 0.0f);
		float speed = WallpaperEngine::Maths::randomFloat (m_rng, emitter.speedMin, emitter.speedMax);
		p.velocity = direction * speed;
	    } else {
		// No emitter speed specified, velocity will be set by initializers
		p.velocity = glm::vec3 (0.0f);
	    }

	    p.acceleration = glm::vec3 (0.0f);
	    p.rotation = glm::vec3 (0.0f);
	    p.angularVelocity = glm::vec3 (0.0f);
	    p.angularAcceleration = glm::vec3 (0.0f);

	    p.color = this->spawnColor ();
	    p.ownColor = m_firstColor;
	    p.alpha = 1.0f * m_override.alpha->value->getFloat ();
	    p.size = 20.0f * m_override.size->value->getFloat ();
	    p.lifetime = lifetime;
	    p.age = 0.0f;
	    p.alive = true;
	    p.frame = -1.0f;

	    p.initial.color = p.color;
	    p.initial.alpha = p.alpha;
	    p.initial.size = p.size;
	    p.initial.lifetime = p.lifetime;

	    // Reset oscillator state for reused particles
	    p.oscillateAlpha = {};
	    p.oscillateSize = {};
	    p.oscillatePosition = {};
	    p.trail.clear ();
	    p.id = ++m_lastId;

	    for (auto& init : m_initializers) {
		init (p);
	    }

	    count++;
	}
    };
}

// ========== INITIALIZERS ==========

void CParticle::setupInitializers () {
    for (const auto& initializer : m_particle.initializers) {
	if (!initializer) {
	    continue;
	}

	InitializerFunc func;

	if (initializer->is<ColorRandomInitializer> ()) {
	    func = createColorRandomInitializer (*initializer->as<ColorRandomInitializer> ());
	} else if (initializer->is<SizeRandomInitializer> ()) {
	    func = createSizeRandomInitializer (*initializer->as<SizeRandomInitializer> ());
	} else if (initializer->is<AlphaRandomInitializer> ()) {
	    func = createAlphaRandomInitializer (*initializer->as<AlphaRandomInitializer> ());
	} else if (initializer->is<LifetimeRandomInitializer> ()) {
	    const auto& lifeInit = *initializer->as<LifetimeRandomInitializer> ();
	    m_uniformLifetimes = (lifeInit.min->value->getFloat () == lifeInit.max->value->getFloat ());
	    func = createLifetimeRandomInitializer (lifeInit);
	} else if (initializer->is<VelocityRandomInitializer> ()) {
	    func = createVelocityRandomInitializer (*initializer->as<VelocityRandomInitializer> ());
	} else if (initializer->is<RotationRandomInitializer> ()) {
	    func = createRotationRandomInitializer (*initializer->as<RotationRandomInitializer> ());
	} else if (initializer->is<AngularVelocityRandomInitializer> ()) {
	    func = createAngularVelocityRandomInitializer (*initializer->as<AngularVelocityRandomInitializer> ());
	} else if (initializer->is<TurbulentVelocityRandomInitializer> ()) {
	    func = createTurbulentVelocityRandomInitializer (*initializer->as<TurbulentVelocityRandomInitializer> ());
	} else if (initializer->is<MapSequenceAroundControlPointInitializer> ()) {
	    func = createMapSequenceAroundControlPointInitializer (
		*initializer->as<MapSequenceAroundControlPointInitializer> ()
	    );
	} else {
	    sLog.out ("Unknown initializer type");
	}

	if (func) {
	    m_initializers.push_back (std::move (func));
	}
    }
}

InitializerFunc CParticle::createColorRandomInitializer (const ColorRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();

    return [this, minValue, maxValue] (ParticleInstance& p) {
	p.ownColor = Data::Builders::ColorBuilder::fromBytes (
	    WallpaperEngine::Maths::randomVec3 (m_rng, minValue->getVec3 (), maxValue->getVec3 ())
	);
	// measured: with a color of the layer it turns into that one, which then counts twice. See docs/origin
	p.color = this->hasLayerColor () ? this->layerColor () * this->layerColor () : p.ownColor;
	p.initial.color = p.color;
    };
}

InitializerFunc CParticle::createSizeRandomInitializer (const SizeRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* exponentValue = init.exponent->value.get ();
    DynamicValue* sizeOverride = m_override.size->value.get ();

    return [this, minValue, maxValue, exponentValue, sizeOverride] (ParticleInstance& p) {
	float t = WallpaperEngine::Maths::randomFloat (m_rng, 0.0f, 1.0f);
	float exponent = exponentValue->getFloat ();
	float min = minValue->getFloat ();
	float max = maxValue->getFloat ();

	// Apply exponent for non-linear distribution
	float adjustedT = std::pow (t, exponent);
	p.size = (min + adjustedT * (max - min)) * sizeOverride->getFloat () / 2.0f;
	p.initial.size = p.size;
    };
}

InitializerFunc CParticle::createAlphaRandomInitializer (const AlphaRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* alphaOverride = m_override.alpha->value.get ();

    return [this, minValue, maxValue, alphaOverride] (ParticleInstance& p) {
	p.alpha = WallpaperEngine::Maths::randomFloat (m_rng, minValue->getFloat (), maxValue->getFloat ())
	    * alphaOverride->getFloat ();
	p.initial.alpha = p.alpha;
    };
}

InitializerFunc CParticle::createLifetimeRandomInitializer (const LifetimeRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* lifetimeOverride = m_override.lifetime->value.get ();

    return [this, minValue, maxValue, lifetimeOverride] (ParticleInstance& p) {
	p.lifetime = WallpaperEngine::Maths::randomFloat (m_rng, minValue->getFloat (), maxValue->getFloat ())
	    * lifetimeOverride->getFloat ();
	p.initial.lifetime = p.lifetime;
    };
}

InitializerFunc CParticle::createVelocityRandomInitializer (const VelocityRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* speedOverride = m_override.speed->value.get ();

    return [this, minValue, maxValue, speedOverride] (ParticleInstance& p) {
	glm::vec3 vel = WallpaperEngine::Maths::randomVec3 (m_rng, minValue->getVec3 (), maxValue->getVec3 ())
	    * speedOverride->getFloat ();
	vel.y = -vel.y;
	p.velocity += vel;
    };
}

InitializerFunc CParticle::createRotationRandomInitializer (const RotationRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();

    return [this, minValue, maxValue] (ParticleInstance& p) {
	p.rotation = WallpaperEngine::Maths::randomVec3 (m_rng, minValue->getVec3 (), maxValue->getVec3 ());
    };
}

InitializerFunc CParticle::createAngularVelocityRandomInitializer (const AngularVelocityRandomInitializer& init) {
    DynamicValue* minValue = init.min->value.get ();
    DynamicValue* maxValue = init.max->value.get ();
    DynamicValue* exponentValue = init.exponent->value.get ();

    return [this, minValue, maxValue, exponentValue] (ParticleInstance& p) {
	glm::vec3 minVec = minValue->getVec3 ();
	glm::vec3 maxVec = maxValue->getVec3 ();
	float exponent = exponentValue->getFloat ();

	// Apply exponent bias to random distribution
	// exponent = 1: uniform distribution
	// exponent -> 0: bias towards max
	// exponent >= 2: bias towards min
	glm::vec3 result;
	for (int i = 0; i < 3; i++) {
	    float t = WallpaperEngine::Maths::randomFloat (m_rng, 0.0f, 1.0f);
	    t = std::pow (t, exponent);
	    result[i] = minVec[i] + t * (maxVec[i] - minVec[i]);
	}

	p.angularVelocity = result;
    };
}

InitializerFunc CParticle::createTurbulentVelocityRandomInitializer (const TurbulentVelocityRandomInitializer& init) {
    DynamicValue* speedMin = init.speedMin->value.get ();
    DynamicValue* speedMax = init.speedMax->value.get ();
    DynamicValue* offsetVal = init.offset->value.get ();
    DynamicValue* scaleVal = init.scale->value.get ();
    DynamicValue* forwardVal = init.forward->value.get ();
    DynamicValue* timeScaleVal = init.timeScale->value.get ();
    DynamicValue* phaseMinVal = init.phaseMin->value.get ();
    DynamicValue* phaseMaxVal = init.phaseMax->value.get ();
    DynamicValue* rightVal = init.right->value.get ();
    DynamicValue* speedOverride = m_override.speed->value.get ();

    return [this, speedMin, speedMax, offsetVal, scaleVal, forwardVal, timeScaleVal, phaseMinVal, phaseMaxVal, rightVal,
	    speedOverride] (ParticleInstance& p) {
	// Get direction parameters
	glm::vec3 forward = forwardVal->getVec3 ();
	glm::vec3 right = rightVal->getVec3 ();
	// Y-flip for coordinate system conversion
	forward.y = -forward.y;
	right.y = -right.y;

	if (glm::length (forward) > 0.0001f) {
	    forward = glm::normalize (forward);
	} else {
	    // Default forward direction when not specified (up in centered space)
	    forward = glm::vec3 (0.0f, 1.0f, 0.0f);
	}
	if (glm::length (right) > 0.0001f) {
	    right = glm::normalize (right);
	} else {
	    right = glm::vec3 (1.0f, 0.0f, 0.0f);
	}

	float speed = WallpaperEngine::Maths::randomFloat (m_rng, speedMin->getFloat (), speedMax->getFloat ());
	float scale = scaleVal->getFloat ();
	float offset = offsetVal->getFloat ();
	float timeScale = timeScaleVal->getFloat ();
	float phaseMin = phaseMinVal->getFloat ();
	float phaseMax = phaseMaxVal->getFloat ();

	// Sample noise at particle position + time-based offset.
	// timescale shifts the noise field over time so particles spawned at different
	// times get gradually changing directions (creates smooth evolving vapor stream).
	// Position component provides spatial coherence for nearby particles.
	glm::vec3 noisePos = p.position * 0.1f;
	noisePos += glm::vec3 (static_cast<float> (m_clock) * timeScale);

	// Phase adds per-particle randomization to noise position
	float phase = WallpaperEngine::Maths::randomFloat (m_rng, phaseMin, phaseMax);
	glm::vec3 samplePos = noisePos + glm::vec3 (phase, phase * 0.7f, phase * 1.3f);

	// Sample curl noise for direction and normalize
	glm::vec3 result = curlNoise (samplePos);
	float len = glm::length (result);
	if (len < 0.0001f) {
	    result = forward;
	} else {
	    result = result / len;
	}

	// Scale limits how far direction can deviate from forward
	if (scale < 2.0f) {
	    float cosAngle = glm::dot (result, forward);
	    float angle = std::acos (glm::clamp (cosAngle, -1.0f, 1.0f)) / glm::pi<float> ();
	    float maxAngle = scale / 2.0f;

	    if (angle > maxAngle && maxAngle > 0.0001f) {
		glm::vec3 axis = glm::cross (result, forward);
		float axisLen = glm::length (axis);
		if (axisLen > 0.0001f) {
		    axis = axis / axisLen;
		    float rotAngle = (angle - maxAngle) * glm::pi<float> ();
		    glm::mat3 rot = glm::mat3 (glm::rotate (glm::mat4 (1.0f), rotAngle, axis));
		    result = rot * result;
		}
	    }
	}

	// Offset rotates result around right axis (tilts up/down)
	if (std::abs (offset) > 0.0001f) {
	    glm::mat3 rot = glm::mat3 (glm::rotate (glm::mat4 (1.0f), -offset, right));
	    result = rot * result;
	}

	// For 2D/orthographic particles (flags & 4 == 0), project direction onto XY plane.
	// curlNoise is 3D but z-drift is meaningless for 2D particles and causes
	// rope segments to diverge in depth, breaking visual connectivity.
	if ((m_particle.flags & 4) == 0 && getScene ().getCamera ().isOrthogonal ()) {
	    result.z = 0.0f;
	    float len2d = glm::length (result);
	    if (len2d > 0.0001f) {
		result /= len2d;
	    }
	}

	// Apply speed and instance override
	glm::vec3 finalVel = result * speed * speedOverride->getFloat ();

	p.velocity += finalVel;
    };
}

InitializerFunc
CParticle::createMapSequenceAroundControlPointInitializer (const MapSequenceAroundControlPointInitializer& init) {
    return [this, controlPoint = init.controlPoint->value.get (), count = init.count->value.get (),
	    axis = init.axis->value.get (), bounds = init.bounds->value.get (), mirror = init.mirror,
	    speedMin = init.speedMin->value.get (), speedMax = init.speedMax->value.get (),
	    speedOverride = m_override.speed->value.get (), index = 0u] (ParticleInstance& p) mutable {
	const int point = static_cast<int> (controlPoint->getFloat ());
	const bool exists = point >= 0 && point < static_cast<int> (m_controlPoints.size ());
	const glm::vec3 center = exists ? m_controlPoints[point].position : glm::vec3 (0.0f);
	const glm::vec3 down (1.0f, -1.0f, 1.0f);
	const glm::vec2 limits = bounds->getVec2 ();
	const float part = sequencePart (index++, count->getFloat (), mirror);
	const glm::vec3 speed = WallpaperEngine::Maths::randomVec3 (m_rng, speedMin->getVec3 (), speedMax->getVec3 ());
	const RingPlace place = placeOnRing (
	    (p.position - center) * down, axis->getVec3 (), glm::mix (limits.x, limits.y, part), speed
	);

	p.position = center + place.position * down;
	p.velocity += place.velocity * down * speedOverride->getFloat ();
    };
}

// ========== OPERATORS ==========

void CParticle::setupOperators () {
    for (const auto& op : m_particle.operators) {
	if (!op) {
	    continue;
	}

	OperatorFunc func;

	if (op->is<MovementOperator> ()) {
	    func = createMovementOperator (*op->as<MovementOperator> ());
	} else if (op->is<AngularMovementOperator> ()) {
	    func = createAngularMovementOperator (*op->as<AngularMovementOperator> ());
	} else if (op->is<AlphaFadeOperator> ()) {
	    func = createAlphaFadeOperator (*op->as<AlphaFadeOperator> ());
	} else if (op->is<SizeChangeOperator> ()) {
	    func = createSizeChangeOperator (*op->as<SizeChangeOperator> ());
	} else if (op->is<AlphaChangeOperator> ()) {
	    func = createAlphaChangeOperator (*op->as<AlphaChangeOperator> ());
	} else if (op->is<ColorChangeOperator> ()) {
	    func = createColorChangeOperator (*op->as<ColorChangeOperator> ());
	} else if (op->is<TurbulenceOperator> ()) {
	    func = createTurbulenceOperator (*op->as<TurbulenceOperator> ());
	} else if (op->is<VortexOperator> ()) {
	    func = createVortexOperator (*op->as<VortexOperator> ());
	} else if (op->is<ControlPointAttractOperator> ()) {
	    func = createControlPointAttractOperator (*op->as<ControlPointAttractOperator> ());
	} else if (op->is<OscillateAlphaOperator> ()) {
	    func = createOscillateAlphaOperator (*op->as<OscillateAlphaOperator> ());
	} else if (op->is<OscillateSizeOperator> ()) {
	    func = createOscillateSizeOperator (*op->as<OscillateSizeOperator> ());
	} else if (op->is<OscillatePositionOperator> ()) {
	    func = createOscillatePositionOperator (*op->as<OscillatePositionOperator> ());
	} else {
	    sLog.out ("Unknown operator type");
	}

	if (func) {
	    m_operators.push_back (std::move (func));
	}
    }
}

OperatorFunc CParticle::createMovementOperator (const MovementOperator& op) {
    DynamicValue* dragValue = op.drag->value.get ();
    DynamicValue* gravityValue = op.gravity->value.get ();
    DynamicValue* speedOverride = m_override.speed->value.get ();

    return [dragValue, gravityValue, speedOverride] (
	       std::vector<ParticleInstance>& particles, uint32_t count, const std::vector<ControlPointData>&, float,
	       float dt
	   ) {
	float speed = speedOverride->getFloat ();
	float drag = dragValue->getFloat ();
	glm::vec3 gravity = gravityValue->getVec3 ();
	// Flip gravity Y for centered space
	gravity.y = -gravity.y;

	for (uint32_t i = 0; i < count; i++) {
	    auto& p = particles[i];
	    if (!p.alive) {
		continue;
	    }

	    // Update position FIRST using current velocity
	    // Velocity is already scaled by speed override
	    p.position += p.velocity * dt;

	    // Then apply forces to modify velocity for NEXT frame
	    // Apply gravity
	    p.velocity += gravity * dt * speed;

	    // Apply drag (velocity decay)
	    // Clamp to prevent velocity reversal if drag*dt > 1.0
	    float dragFactor = 1.0f - (drag * dt);
	    if (dragFactor < 0.0f) {
		dragFactor = 0.0f;
	    }
	    p.velocity *= dragFactor;
	}
    };
}

OperatorFunc CParticle::createAngularMovementOperator (const AngularMovementOperator& op) {
    DynamicValue* dragValue = op.drag->value.get ();
    DynamicValue* forceValue = op.force->value.get ();
    DynamicValue* speedOverride = m_override.speed->value.get ();

    return [dragValue, forceValue, speedOverride] (
	       std::vector<ParticleInstance>& particles, uint32_t count, const std::vector<ControlPointData>&, float,
	       float dt
	   ) {
	float drag = dragValue->getFloat ();
	float speed = speedOverride->getFloat ();
	glm::vec3 force = forceValue->getVec3 ();

	for (uint32_t i = 0; i < count; i++) {
	    auto& p = particles[i];
	    if (!p.alive) {
		continue;
	    }

	    // Update rotation using current angular velocity
	    p.rotation += p.angularVelocity * dt * speed;

	    // Apply force (angular acceleration)
	    p.angularVelocity += force * dt;

	    // Apply drag (angular velocity decay)
	    // Positive drag slows down, negative drag speeds up
	    // Clamp to prevent velocity reversal if drag*dt > 1.0
	    float dragFactor = 1.0f - (drag * dt);
	    if (dragFactor < 0.0f) {
		dragFactor = 0.0f;
	    }
	    p.angularVelocity *= dragFactor;

	    // Wrap rotation to prevent floating-point precision issues
	    const float pi = glm::pi<float> ();
	    const float two_pi = glm::two_pi<float> ();
	    for (int j = 0; j < 3; j++) {
		while (p.rotation[j] > pi) {
		    p.rotation[j] -= two_pi;
		}
		while (p.rotation[j] < -pi) {
		    p.rotation[j] += two_pi;
		}
	    }
	}
    };
}

OperatorFunc CParticle::createAlphaFadeOperator (const AlphaFadeOperator& op) {
    DynamicValue* fadeInTimeValue = op.fadeInTime->value.get ();
    DynamicValue* fadeOutTimeValue = op.fadeOutTime->value.get ();

    return
	[fadeInTimeValue, fadeOutTimeValue] (
	    std::vector<ParticleInstance>& particles, uint32_t count, const std::vector<ControlPointData>&, float, float
	) {
	    float fadeInTime = fadeInTimeValue->getFloat ();
	    float fadeOutTime = fadeOutTimeValue->getFloat ();

	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}

		float life = p.getLifetimePos ();

		if (life <= fadeInTime) {
		    float fade = WallpaperEngine::Maths::fadeValue (life, 0.0f, fadeInTime, 0.0f, 1.0f);
		    p.alpha = p.initial.alpha * fade;
		} else if (life > fadeOutTime) {
		    float fade = 1.0f - WallpaperEngine::Maths::fadeValue (life, fadeOutTime, 1.0f, 0.0f, 1.0f);
		    p.alpha = p.initial.alpha * fade;
		} else {
		    p.alpha = p.initial.alpha;
		}

		// Update oscillator base so oscillateAlpha combines properly
		p.oscillateAlpha.base = p.alpha;
	    }
	};
}

OperatorFunc CParticle::createSizeChangeOperator (const SizeChangeOperator& op) {
    DynamicValue* startTimeValue = op.startTime->value.get ();
    DynamicValue* endTimeValue = op.endTime->value.get ();
    DynamicValue* startValueValue = op.startValue->value.get ();
    DynamicValue* endValueValue = op.endValue->value.get ();

    return
	[startTimeValue, endTimeValue, startValueValue, endValueValue] (
	    std::vector<ParticleInstance>& particles, uint32_t count, const std::vector<ControlPointData>&, float, float
	) {
	    float startTime = startTimeValue->getFloat ();
	    float endTime = endTimeValue->getFloat ();
	    float startValue = startValueValue->getFloat ();
	    float endValue = endValueValue->getFloat ();

	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}

		float life = p.getLifetimePos ();
		float multiplier = WallpaperEngine::Maths::fadeValue (life, startTime, endTime, startValue, endValue);
		p.size = p.initial.size * multiplier;

		// Update oscillator base so oscillateSize combines properly
		p.oscillateSize.base = p.size;
	    }
	};
}

OperatorFunc CParticle::createAlphaChangeOperator (const AlphaChangeOperator& op) {
    DynamicValue* startTimeValue = op.startTime->value.get ();
    DynamicValue* endTimeValue = op.endTime->value.get ();
    DynamicValue* startValueValue = op.startValue->value.get ();
    DynamicValue* endValueValue = op.endValue->value.get ();

    return
	[startTimeValue, endTimeValue, startValueValue, endValueValue] (
	    std::vector<ParticleInstance>& particles, uint32_t count, const std::vector<ControlPointData>&, float, float
	) {
	    float startTime = startTimeValue->getFloat ();
	    float endTime = endTimeValue->getFloat ();
	    float startValue = startValueValue->getFloat ();
	    float endValue = endValueValue->getFloat ();

	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}

		float life = p.getLifetimePos ();
		float multiplier = WallpaperEngine::Maths::fadeValue (life, startTime, endTime, startValue, endValue);
		p.alpha = p.initial.alpha * multiplier;

		// Update oscillator base so oscillateAlpha combines properly
		p.oscillateAlpha.base = p.alpha;
	    }
	};
}

OperatorFunc CParticle::createColorChangeOperator (const ColorChangeOperator& op) {
    DynamicValue* startTimeValue = op.startTime->value.get ();
    DynamicValue* endTimeValue = op.endTime->value.get ();
    DynamicValue* startValueValue = op.startValue->value.get ();
    DynamicValue* endValueValue = op.endValue->value.get ();

    return
	[this, startTimeValue, endTimeValue, startValueValue, endValueValue] (
	    std::vector<ParticleInstance>& particles, uint32_t count, const std::vector<ControlPointData>&, float, float
	) {
	    float startTime = startTimeValue->getFloat ();
	    float endTime = endTimeValue->getFloat ();
	    glm::vec3 startValue = startValueValue->getVec3 ();
	    glm::vec3 endValue = endValueValue->getVec3 ();

	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];
		if (!p.alive) {
		    continue;
		}

		float life = p.getLifetimePos ();

		glm::vec3 start = startValue, end = endValue;
		if (this->hasLayerColor ()) {
		    start = WallpaperEngine::Maths::recolor (start, p.ownColor, this->layerColor ());
		    end = WallpaperEngine::Maths::recolor (end, p.ownColor, this->layerColor ());
		}

		glm::vec3 color;
		color.r = WallpaperEngine::Maths::fadeValue (life, startTime, endTime, start.r, end.r);
		color.g = WallpaperEngine::Maths::fadeValue (life, startTime, endTime, start.g, end.g);
		color.b = WallpaperEngine::Maths::fadeValue (life, startTime, endTime, start.b, end.b);

		p.color *= color;
	    }
	};
}

OperatorFunc CParticle::createTurbulenceOperator (const TurbulenceOperator& op) {
    DynamicValue* scaleValue = op.scale->value.get ();
    DynamicValue* speedMinValue = op.speedMin->value.get ();
    DynamicValue* speedMaxValue = op.speedMax->value.get ();
    DynamicValue* timeScaleValue = op.timeScale->value.get ();
    DynamicValue* maskValue = op.mask->value.get ();
    DynamicValue* phaseMinValue = op.phaseMin->value.get ();
    DynamicValue* phaseMaxValue = op.phaseMax->value.get ();
    DynamicValue* speedOverride = m_override.speed->value.get ();

    // Phase and speed are randomized once per operator instance, not per particle
    const float phase
	= WallpaperEngine::Maths::randomFloat (m_rng, phaseMinValue->getFloat (), phaseMaxValue->getFloat ());
    const float turbSpeed
	= WallpaperEngine::Maths::randomFloat (m_rng, speedMinValue->getFloat (), speedMaxValue->getFloat ());

    return [this, sound = op.sound, scaleValue, timeScaleValue, maskValue, speedOverride, phase, turbSpeed] (
	       std::vector<ParticleInstance>& particles, uint32_t count, const std::vector<ControlPointData>&,
	       float currentTime, float dt
	   ) {
	const float noiseScale = scaleValue->getFloat () * 2.0f;
	const float timeScale = timeScaleValue->getFloat ();
	const glm::vec3 mask = maskValue->getVec3 ();
	const float speed = speedOverride->getFloat () * this->getSoundFactor (sound);

	if (turbSpeed <= 0.0001f || speed == 0.0f) {
	    return;
	}

	for (size_t i = 0; i < count; ++i) {
	    ParticleInstance& p = particles[i];
	    if (!p.alive) {
		continue;
	    }

	    glm::vec3 noisePos = p.position;
	    noisePos.x += phase + timeScale * currentTime;
	    noisePos *= noiseScale;

	    glm::vec3 curlDir = curlNoise (noisePos);
	    const float len = glm::length (curlDir);
	    if (len > 0.0001f) {
		curlDir = (curlDir / len) * turbSpeed;
	    }

	    curlDir *= mask;
	    p.velocity += curlDir * dt * speed;
	}
    };
}

OperatorFunc CParticle::createVortexOperator (const VortexOperator& op) {
    int controlPoint = op.controlPoint;
    int flags = op.flags;
    DynamicValue* axisValue = op.axis->value.get ();
    DynamicValue* offsetValue = op.offset->value.get ();
    DynamicValue* distanceInnerValue = op.distanceInner->value.get ();
    DynamicValue* distanceOuterValue = op.distanceOuter->value.get ();
    DynamicValue* speedInnerValue = op.speedInner->value.get ();
    DynamicValue* speedOuterValue = op.speedOuter->value.get ();
    DynamicValue* centerForceValue = op.centerForce->value.get ();
    DynamicValue* ringRadiusValue = op.ringRadius->value.get ();
    DynamicValue* ringWidthValue = op.ringWidth->value.get ();
    DynamicValue* ringPullDistanceValue = op.ringPullDistance->value.get ();
    DynamicValue* ringPullForceValue = op.ringPullForce->value.get ();
    DynamicValue* speedOverride = m_override.speed->value.get ();

    // Extract flag bits
    bool infiniteAxis = (flags & 1) != 0;
    bool maintainDistance = (flags & 2) != 0;
    bool ringShape = (flags & 4) != 0;

    return [this, sound = op.sound, controlPoint, axisValue, offsetValue, distanceInnerValue, distanceOuterValue, speedInnerValue,
	    speedOuterValue, centerForceValue, ringRadiusValue, ringWidthValue, ringPullDistanceValue,
	    ringPullForceValue, infiniteAxis, maintainDistance, ringShape, speedOverride] (
	       std::vector<ParticleInstance>& particles, uint32_t count,
	       const std::vector<ControlPointData>& controlPoints, float, float dt
	   ) {
	const float soundFactor = this->getSoundFactor (sound);

	if (soundFactor == 0.0f) {
	    return;
	}

	glm::vec3 axis = axisValue->getVec3 ();
	const glm::vec3 offset = offsetValue->getVec3 () * glm::vec3 (1.0f, -1.0f, 1.0f);
	float distanceInner = distanceInnerValue->getFloat ();
	float distanceOuter = distanceOuterValue->getFloat ();
	float speedInner = speedInnerValue->getFloat ();
	float speedOuter = speedOuterValue->getFloat ();
	float centerForce = centerForceValue->getFloat ();
	float ringRadius = ringRadiusValue->getFloat ();
	float ringWidth = ringWidthValue->getFloat ();
	float ringPullDistance = ringPullDistanceValue->getFloat ();
	float ringPullForce = ringPullForceValue->getFloat ();

	speedInner *= soundFactor;
	speedOuter *= soundFactor;

	// Get vortex center from control point
	glm::vec3 center = glm::vec3 (0.0f);
	if (controlPoint >= 0 && controlPoint < static_cast<int> (controlPoints.size ())) {
	    center = controlPoints[controlPoint].position + offset;
	} else {
	    center = offset;
	}

	// Normalize axis
	if (glm::length (axis) > 0.0f) {
	    axis = glm::normalize (axis);
	} else {
	    axis = glm::vec3 (0.0f, 0.0f, 1.0f); // Default to Z-axis
	}

	for (uint32_t i = 0; i < count; i++) {
	    auto& p = particles[i];
	    if (!p.alive) {
		continue;
	    }

	    // Calculate vector from center to particle
	    glm::vec3 toParticle = p.position - center;

	    // For infinite axis mode, project onto plane perpendicular to axis (cylinder shape)
	    // Otherwise use full 3D distance (sphere shape)
	    float axialDistance = 0.0f;
	    glm::vec3 radialVector = toParticle;
	    if (infiniteAxis) {
		// Project out the axis component
		axialDistance = glm::dot (toParticle, axis);
		radialVector = toParticle - axis * axialDistance;
	    }

	    float distance = glm::length (radialVector);

	    // Compute tangent direction (perpendicular to both axis and radial vector)
	    glm::vec3 tangent = glm::cross (axis, radialVector);
	    if (glm::length (tangent) > 0.001f) {
		tangent = glm::normalize (tangent);
	    } else {
		continue; // Particle is on the axis
	    }

	    // Calculate spin speed and apply forces based on mode
	    float speed = 0.0f;
	    glm::vec3 radialForce = glm::vec3 (0.0f);

	    if (ringShape) {
		// Ring mode: hollow center with ring-shaped influence zone
		float ringInner = ringRadius - ringWidth * 0.5f;
		float ringOuter = ringRadius + ringWidth * 0.5f;

		if (distance < ringInner) {
		    // Inside the ring's hollow center - no spin, but may be pulled outward
		    speed = 0.0f;
		} else if (distance <= ringOuter) {
		    // Inside the ring - full effect
		    float t = (distance - ringInner) / ringWidth;
		    speed = glm::mix (speedInner, speedOuter, t);
		} else if (distance <= ringOuter + ringPullDistance) {
		    // Outside ring but within pull distance - attract toward ring
		    float pullT = (distance - ringOuter) / ringPullDistance;
		    speed = speedOuter * (1.0f - pullT);
		    // Pull toward ring
		    if (distance > 0.001f) {
			glm::vec3 towardRing = -glm::normalize (radialVector);
			radialForce = towardRing * ringPullForce * pullT;
		    }
		} else {
		    // Too far from ring - no effect
		    speed = 0.0f;
		}
	    } else {
		// Standard vortex mode
		float disMid = distanceOuter - distanceInner + 0.1f;

		if (disMid < 0 || distance < distanceInner) {
		    speed = speedInner;
		} else if (distance > distanceOuter) {
		    speed = speedOuter;
		} else {
		    float t = (distance - distanceInner) / disMid;
		    speed = glm::mix (speedInner, speedOuter, t);
		}
	    }

	    // Apply tangential velocity (spinning)
	    p.velocity += tangent * speed * dt * speedOverride->getFloat ();

	    // Apply radial force (ring pull)
	    p.velocity += radialForce * dt * speedOverride->getFloat ();

	    // Apply center force when maintain distance is enabled
	    if (maintainDistance && distance > 0.001f) {
		glm::vec3 towardCenter = -glm::normalize (radialVector);
		p.velocity += towardCenter * centerForce * dt * speedOverride->getFloat ();
	    }
	}
    };
}

OperatorFunc CParticle::createControlPointAttractOperator (const ControlPointAttractOperator& op) {
    int controlPoint = op.controlPoint;
    DynamicValue* scaleValue = op.scale->value.get ();
    DynamicValue* thresholdValue = op.threshold->value.get ();
    DynamicValue* speedOverride = m_override.speed->value.get ();

    return [controlPoint, scaleValue, thresholdValue, speedOverride] (
	       std::vector<ParticleInstance>& particles, uint32_t count,
	       const std::vector<ControlPointData>& controlPoints, float currentTime, float dt
	   ) {
	// Get dynamic values
	float scale = scaleValue->getFloat ();
	float threshold = thresholdValue->getFloat ();

	// Get control point position
	if (controlPoint < 0 || controlPoint >= static_cast<int> (controlPoints.size ())) {
	    return;
	}

	glm::vec3 center = controlPoints[controlPoint].position;

	// Apply attraction force to all particles within threshold
	for (uint32_t i = 0; i < count; i++) {
	    auto& p = particles[i];
	    if (!p.alive) {
		continue;
	    }

	    // Calculate distance and direction to control point
	    glm::vec3 toCenter = center - p.position;
	    float distance = glm::length (toCenter);

	    // Only apply force if within threshold
	    if (distance > 0.001f && distance < threshold) {
		// Normalize direction
		glm::vec3 direction = toCenter / distance;

		// it gets weaker with the distance, until there's nothing left at the threshold
		glm::vec3 forceVec = direction * scale * (1.0f - distance / threshold) * dt;
		p.velocity += forceVec * speedOverride->getFloat ();
	    }
	}
    };
}

OperatorFunc CParticle::createOscillateAlphaOperator (const OscillateAlphaOperator& op) {
    DynamicValue* freqMinValue = op.frequencyMin->value.get ();
    DynamicValue* freqMaxValue = op.frequencyMax->value.get ();
    DynamicValue* scaleMinValue = op.scaleMin->value.get ();
    DynamicValue* scaleMaxValue = op.scaleMax->value.get ();
    DynamicValue* phaseMinValue = op.phaseMin->value.get ();
    DynamicValue* phaseMaxValue = op.phaseMax->value.get ();

    return
	[this, freqMinValue, freqMaxValue, scaleMinValue, scaleMaxValue, phaseMinValue, phaseMaxValue] (
	    std::vector<ParticleInstance>& particles, uint32_t count, const std::vector<ControlPointData>&, float, float
	) {
	    float freqMin = freqMinValue->getFloat ();
	    float freqMax = freqMaxValue->getFloat ();
	    float scaleMin = scaleMinValue->getFloat ();
	    float scaleMax = scaleMaxValue->getFloat ();
	    float phaseMin = phaseMinValue->getFloat ();
	    float phaseMax = phaseMaxValue->getFloat ();

	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];

		// Initialize per-particle oscillator values on first use
		if (!p.oscillateAlpha.initialized) {
		    p.oscillateAlpha.frequency = WallpaperEngine::Maths::randomFloat (m_rng, freqMin, freqMax);
		    p.oscillateAlpha.scale = WallpaperEngine::Maths::randomFloat (m_rng, scaleMin, scaleMax);
		    p.oscillateAlpha.phase
			= WallpaperEngine::Maths::randomFloat (m_rng, phaseMin, phaseMax + 2.0f * glm::pi<float> ());
		    p.oscillateAlpha.base = p.alpha; // Capture initial base
		    p.oscillateAlpha.initialized = true;
		}

		// Calculate oscillation: interpolate between scaleMin and scaleMax using cosine wave
		float w = p.oscillateAlpha.frequency;
		float t = p.age;
		float cosVal = (std::cos (w * t + p.oscillateAlpha.phase) + 1.0f) * 0.5f;
		float multiplier = glm::mix (scaleMin, scaleMax, cosVal);

		// Apply to base value (alphafade updates base each frame if present)
		p.alpha = p.oscillateAlpha.base * multiplier;
	    }
	};
}

OperatorFunc CParticle::createOscillateSizeOperator (const OscillateSizeOperator& op) {
    DynamicValue* freqMinValue = op.frequencyMin->value.get ();
    DynamicValue* freqMaxValue = op.frequencyMax->value.get ();
    DynamicValue* scaleMinValue = op.scaleMin->value.get ();
    DynamicValue* scaleMaxValue = op.scaleMax->value.get ();
    DynamicValue* phaseMinValue = op.phaseMin->value.get ();
    DynamicValue* phaseMaxValue = op.phaseMax->value.get ();

    return
	[this, freqMinValue, freqMaxValue, scaleMinValue, scaleMaxValue, phaseMinValue, phaseMaxValue] (
	    std::vector<ParticleInstance>& particles, uint32_t count, const std::vector<ControlPointData>&, float, float
	) {
	    float freqMin = freqMinValue->getFloat ();
	    float freqMax = freqMaxValue->getFloat ();
	    float scaleMin = scaleMinValue->getFloat ();
	    float scaleMax = scaleMaxValue->getFloat ();
	    float phaseMin = phaseMinValue->getFloat ();
	    float phaseMax = phaseMaxValue->getFloat ();

	    for (uint32_t i = 0; i < count; i++) {
		auto& p = particles[i];

		// Initialize per-particle oscillator values on first use
		if (!p.oscillateSize.initialized) {
		    p.oscillateSize.frequency = WallpaperEngine::Maths::randomFloat (m_rng, freqMin, freqMax);
		    p.oscillateSize.scale = WallpaperEngine::Maths::randomFloat (m_rng, scaleMin, scaleMax);
		    p.oscillateSize.phase
			= WallpaperEngine::Maths::randomFloat (m_rng, phaseMin, phaseMax + 2.0f * glm::pi<float> ());
		    p.oscillateSize.base = p.size; // Capture initial base
		    p.oscillateSize.initialized = true;
		}

		// Calculate oscillation: interpolate between scaleMin and scaleMax using cosine wave
		float w = p.oscillateSize.frequency;
		float t = p.age;
		float cosVal = (std::cos (w * t + p.oscillateSize.phase) + 1.0f) * 0.5f;
		float multiplier = glm::mix (scaleMin, scaleMax, cosVal);

		// Apply to base value (sizeChange updates base each frame if present)
		p.size = p.oscillateSize.base * multiplier;
	    }
	};
}

OperatorFunc CParticle::createOscillatePositionOperator (const OscillatePositionOperator& op) {
    DynamicValue* freqMinValue = op.frequencyMin->value.get ();
    DynamicValue* freqMaxValue = op.frequencyMax->value.get ();
    DynamicValue* scaleMinValue = op.scaleMin->value.get ();
    DynamicValue* scaleMaxValue = op.scaleMax->value.get ();
    DynamicValue* phaseMinValue = op.phaseMin->value.get ();
    DynamicValue* phaseMaxValue = op.phaseMax->value.get ();
    DynamicValue* maskValue = op.mask->value.get ();
    DynamicValue* speedOverride = m_override.speed->value.get ();

    return [this, freqMinValue, freqMaxValue, scaleMinValue, scaleMaxValue, phaseMinValue, phaseMaxValue, maskValue,
	    speedOverride] (
	       std::vector<ParticleInstance>& particles, uint32_t count, const std::vector<ControlPointData>&, float,
	       float dt
	   ) {
	float freqMin = freqMinValue->getFloat ();
	float freqMax = freqMaxValue->getFloat ();
	float scaleMin = scaleMinValue->getFloat ();
	float scaleMax = scaleMaxValue->getFloat ();
	float phaseMin = phaseMinValue->getFloat ();
	float phaseMax = phaseMaxValue->getFloat ();
	glm::vec3 mask = maskValue->getVec3 ();

	for (uint32_t i = 0; i < count; i++) {
	    auto& p = particles[i];

	    // Initialize per-particle oscillator values on first use (per axis)
	    if (!p.oscillatePosition.initialized) {
		for (int axis = 0; axis < 3; axis++) {
		    p.oscillatePosition.frequency[axis] = WallpaperEngine::Maths::randomFloat (m_rng, freqMin, freqMax);
		    p.oscillatePosition.scale[axis] = WallpaperEngine::Maths::randomFloat (m_rng, scaleMin, scaleMax);
		    p.oscillatePosition.phase[axis]
			= WallpaperEngine::Maths::randomFloat (m_rng, phaseMin, phaseMax + 2.0f * glm::pi<float> ());
		}
		p.oscillatePosition.initialized = true;
	    }

	    // Calculate position delta for each axis
	    float t = p.age;
	    glm::vec3 delta (0.0f);

	    for (int axis = 0; axis < 3; axis++) {
		float w = 2.0f * glm::pi<float> () * p.oscillatePosition.frequency[axis] / (2.0f * glm::pi<float> ());
		// Derivative of cos is -sin, multiply by dt for position change
		float move
		    = -p.oscillatePosition.scale[axis] * w * std::sin (w * t + p.oscillatePosition.phase[axis]) * dt;
		// Apply mask as bias multiplier for this axis
		delta[axis] = move * mask[axis] * speedOverride->getFloat ();
	    }

	    p.position += delta;
	}
    };
}

// ========== RENDERING ==========

void CParticle::setupPass () {
    if (!m_particle.material || !m_particle.material->material || m_particle.material->material->passes.empty ()) {
	sLog.error ("No valid material for particle ", m_particle.name);
	return;
    }

    const auto& firstPass = **m_particle.material->material->passes.begin ();

    // Build override with particle-specific combos
    m_passOverride = std::make_unique<ImageEffectPassOverride> ();
    m_passOverride->combos["THICKFORMAT"] = 1;
    if (m_useRopeRenderer) {
	m_passOverride->shaderOverride = "genericropeparticle";
    }
    if (m_spritesheetFrames > 0) {
	m_passOverride->combos["SPRITESHEET"] = 1;
	// measured: every picture fades into the next one
	m_passOverride->combos["SPRITESHEETBLEND"] = 1;

	// the texture can be larger than the pictures in it
	if (this->sheetWidth () < static_cast<float> (getTexture ()->getTextureWidth (0))) {
	    m_passOverride->combos["SPRITESHEETBLENDNPOT"] = 1;
	}
    }
    if (m_useTrailRenderer) {
	m_passOverride->combos["TRAILRENDERER"] = 1;
    }

    // Force texture 0 to use the input (particle texture) rather than the shader's
    // default "util/white" annotation, which would override it in setupRenderTexture()
    m_passBinds = { { 0, "previous" } };

    // Check if material uses REFRACT combo
    auto refractIt = firstPass.combos.find ("REFRACT");
    m_hasRefract = refractIt != firstPass.combos.end () && refractIt->second != 0;

    // Create the FBO provider for CPass
    m_passFBOProvider = std::make_shared<FBOProvider> (this);

    // For REFRACT: create a copy FBO that shadows _rt_FullFrameBuffer.
    // The REFRACT shader reads g_Texture3 (= _rt_FullFrameBuffer) while we render TO the scene FBO.
    // Reading from the same FBO being rendered to is undefined behavior in OpenGL, causing
    // black reads on NVIDIA. By placing a copy FBO with the same name in our FBOProvider,
    // CPass resolves g_Texture3 to the copy instead. We blit the scene content before each render.
    if (m_hasRefract) {
	auto sceneFBO = getScene ().getFBO ();
	float w = static_cast<float> (sceneFBO->getRealWidth ());
	float h = static_cast<float> (sceneFBO->getRealHeight ());
	m_refractFBO = m_passFBOProvider->create (
	    "_rt_FullFrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0f, { w, h }, { w, h }
	);
    }

    // Create CPass with the WP particle shader
    m_pass = new Effects::CPass (*this, m_passFBOProvider, firstPass, *m_passOverride, m_passBinds, std::nullopt);

    // Set destination to scene FBO and input to particle texture
    m_pass->setDestination (getScene ().getFBO ());
    m_pass->setInput (getTexture ());

    // Set matrix pointers - CPass will dereference these each frame
    m_pass->setModelViewProjectionMatrix (&m_mvpMatrix);
    m_pass->setModelViewProjectionMatrixInverse (&m_mvpMatrixInverse);
    m_pass->setModelMatrix (&m_modelMatrix);
    m_pass->setViewProjectionMatrix (&m_viewProjectionMatrix);

    // Create OpenGL buffers
    GLint prevVAO = 0;
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &prevVAO);

    glGenVertexArrays (1, &m_vao);
    glGenBuffers (1, &m_vbo);
    glGenBuffers (1, &m_ebo);

    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, m_ebo);

    const GLuint program = m_pass->getProgramID ();

    if (m_useRopeRenderer) {
	// Rope vertex layout: 7 attributes, 26 floats/vertex, stride=104 bytes
	// a_PositionVec4(4) + a_TexCoordVec4(4) + a_TexCoordVec4C1(4) + a_TexCoordVec4C2(4)
	// + a_TexCoordVec4C3(4) + a_TexCoordC4(2) + a_Color(4) = 26
	const GLsizei stride = sizeof (float) * ROPE_FLOATS_PER_VERTEX;

	const GLint loc0 = glGetAttribLocation (program, "a_PositionVec4");
	const GLint loc1 = glGetAttribLocation (program, "a_TexCoordVec4");
	const GLint loc2 = glGetAttribLocation (program, "a_TexCoordVec4C1");
	const GLint loc3 = glGetAttribLocation (program, "a_TexCoordVec4C2");
	const GLint loc4 = glGetAttribLocation (program, "a_TexCoordVec4C3");
	const GLint loc5 = glGetAttribLocation (program, "a_TexCoordC4");
	const GLint loc6 = glGetAttribLocation (program, "a_Color");

	if (loc0 >= 0) {
	    glEnableVertexAttribArray (loc0);
	    glVertexAttribPointer (loc0, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 0));
	}
	if (loc1 >= 0) {
	    glEnableVertexAttribArray (loc1);
	    glVertexAttribPointer (loc1, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 4));
	}
	if (loc2 >= 0) {
	    glEnableVertexAttribArray (loc2);
	    glVertexAttribPointer (loc2, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 8));
	}
	if (loc3 >= 0) {
	    glEnableVertexAttribArray (loc3);
	    glVertexAttribPointer (loc3, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 12));
	}
	if (loc4 >= 0) {
	    glEnableVertexAttribArray (loc4);
	    glVertexAttribPointer (loc4, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 16));
	}
	if (loc5 >= 0) {
	    glEnableVertexAttribArray (loc5);
	    glVertexAttribPointer (loc5, 2, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 20));
	}
	if (loc6 >= 0) {
	    glEnableVertexAttribArray (loc6);
	    glVertexAttribPointer (loc6, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 22));
	}
    } else {
	// Sprite vertex layout: 5 attributes, 17 floats/vertex, stride=68 bytes
	// a_Position(3) + a_TexCoordVec4(4) + a_Color(4) + a_TexCoordVec4C1(4) + a_TexCoordC2(2) = 17
	const GLsizei stride = sizeof (float) * SPRITE_FLOATS_PER_VERTEX;

	const GLint loc0 = glGetAttribLocation (program, "a_Position");
	const GLint loc1 = glGetAttribLocation (program, "a_TexCoordVec4");
	const GLint loc2 = glGetAttribLocation (program, "a_Color");
	const GLint loc3 = glGetAttribLocation (program, "a_TexCoordVec4C1");
	const GLint loc4 = glGetAttribLocation (program, "a_TexCoordC2");

	if (loc0 >= 0) {
	    glEnableVertexAttribArray (loc0);
	    glVertexAttribPointer (loc0, 3, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 0));
	}
	if (loc1 >= 0) {
	    glEnableVertexAttribArray (loc1);
	    glVertexAttribPointer (loc1, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 3));
	}
	if (loc2 >= 0) {
	    glEnableVertexAttribArray (loc2);
	    glVertexAttribPointer (loc2, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 7));
	}
	if (loc3 >= 0) {
	    glEnableVertexAttribArray (loc3);
	    glVertexAttribPointer (loc3, 4, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 11));
	}
	if (loc4 >= 0) {
	    glEnableVertexAttribArray (loc4);
	    glVertexAttribPointer (loc4, 2, GL_FLOAT, GL_FALSE, stride, (void*)(sizeof (float) * 15));
	}
    }

    glBindVertexArray (prevVAO);

    setupGeometryCallbacks ();
    setupParticleUniforms ();
}

void CParticle::setupGeometryCallbacks () {
    m_pass->setGeometryCallback (
	// Setup attribs: save current VAO, bind particle VAO
	[this] () {
	    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &m_prevVAO);
	    glBindVertexArray (m_vao);
	},
	// Draw geometry: indexed rendering
	[this] () { glDrawElements (GL_TRIANGLES, m_activeIndexCount, GL_UNSIGNED_INT, nullptr); },
	// Cleanup: restore previous VAO
	[this] () { glBindVertexArray (m_prevVAO); }
    );
}

void CParticle::setupParticleUniforms () {
    // Add particle-specific uniforms from common_particles.h that CPass doesn't provide
    // These are pointer-based: CPass reads the current value each frame
    m_pass->addUniform ("g_ModelMatrixInverse", &m_modelMatrixInverse);
    m_pass->addUniform ("g_OrientationUp", &m_orientationUp);
    m_pass->addUniform ("g_OrientationRight", &m_orientationRight);
    m_pass->addUniform ("g_OrientationForward", &m_orientationForward);
    m_pass->addUniform ("g_ViewUp", &m_viewUp);
    m_pass->addUniform ("g_ViewRight", &m_viewRight);
    m_pass->addUniform ("g_EyePosition", &m_eyePosition);
    m_pass->addUniform ("g_RenderVar0", &m_renderVar0);
    m_pass->addUniform ("g_RenderVar1", &m_renderVar1);
    if (m_spritesheetFrames > 0) {
	m_pass->addUniform ("g_Texture0Resolution", &m_sheetResolution);
    }

    // REFRACT: set g_RefractAmount (shader default 0.05, may not be applied by CPass's parameter system)
    if (m_hasRefract) {
	m_pass->addUniform ("g_RefractAmount", &m_refractAmount);
    }
}

void CParticle::updateMatrices () {
    this->updateModelMatrix ();

    this->updateParticleViewProjection ();
    m_mvpMatrix = m_viewProjectionMatrix * m_modelMatrix;
    m_mvpMatrixInverse = glm::inverse (m_mvpMatrix);

    // particles have their y axis downwards, and turned sprites would be mirrored otherwise
    m_orientationUp = glm::vec3 (0.0f, -1.0f, 0.0f);
    m_orientationRight = glm::vec3 (1.0f, 0.0f, 0.0f);
    m_orientationForward = glm::vec3 (0.0f, 0.0f, 1.0f);
    m_viewUp = glm::vec3 (0.0f, -1.0f, 0.0f);
    m_viewRight = glm::vec3 (1.0f, 0.0f, 0.0f);

    if (const auto& camera = getScene ().getCamera (); !camera.isOrthogonal ()) {
	// measured: sprites look at the camera, but which way is up depends on their system
	const glm::mat3 toWorld = glm::transpose (glm::mat3 (camera.getLookAt ()));
	m_orientationForward = glm::normalize (glm::mat3 (m_modelMatrixInverse) * toWorld[2]);
	const glm::vec3 right = glm::cross (m_orientationForward, m_orientationUp);
	// there is no right when looking straight from above
	m_orientationRight = glm::length (right) > 0.0001f ? glm::normalize (right) : glm::vec3 (1.0f, 0.0f, 0.0f);
	m_orientationUp = glm::cross (m_orientationRight, m_orientationForward);
	m_viewRight = toWorld[0];
	m_viewUp = toWorld[1];
    }

    this->updateParticleRenderVars ();
}

void CParticle::updateModelMatrix () {
    if (m_parent != nullptr) {
	m_modelMatrix = glm::translate (
	    m_parent->m_modelMatrix, glm::vec3 (m_child->origin.x, -m_child->origin.y, m_child->origin.z)
	);
	m_modelMatrix = glm::rotate (m_modelMatrix, -m_child->angles.z, glm::vec3 (0, 0, 1));
	m_modelMatrix = glm::rotate (m_modelMatrix, m_child->angles.y, glm::vec3 (0, 1, 0));
	m_modelMatrix = glm::rotate (m_modelMatrix, -m_child->angles.x, glm::vec3 (1, 0, 0));
	m_modelMatrix = glm::scale (m_modelMatrix, m_child->scale);
	m_modelMatrixInverse = glm::inverse (m_modelMatrix);
	m_transformedOrigin = glm::vec3 (m_modelMatrix[3]);
	return;
    }

    // particles have their y axis downwards everywhere
    if (!getScene ().getCamera ().isOrthogonal ()) {
	m_modelMatrix = glm::scale (this->worldMatrix (m_particle), glm::vec3 (1.0f, -1.0f, 1.0f));
	m_modelMatrixInverse = glm::inverse (m_modelMatrix);
	m_transformedOrigin = glm::vec3 (m_modelMatrix[3]) * glm::vec3 (1.0f, -1.0f, 1.0f);
	return;
    }

    // the origin counts from the lower left corner, this draws from the middle with y down
    const glm::mat4 flip = glm::scale (glm::mat4 (1.0f), glm::vec3 (1.0f, -1.0f, 1.0f));
    const glm::vec3 middle (getScene ().getCamera ().getWidth () / -2.0f, getScene ().getCamera ().getHeight () / 2.0f, 0.0f);
    m_modelMatrix = glm::translate (glm::mat4 (1.0f), middle) * flip * this->worldMatrix (m_particle) * flip;
    m_transformedOrigin = glm::vec3 (m_modelMatrix[3]);
    m_modelMatrix[3] += glm::vec4 (this->parallaxShift (m_particle), 0.0f, 0.0f);
    m_modelMatrixInverse = glm::inverse (m_modelMatrix);
}

void CParticle::updateParticleViewProjection () {
    // measured: children are drawn like the system they belong to, whatever they say themselves
    const CParticle* system = this;
    while (system->m_parent != nullptr) {
	system = system->m_parent;
    }

    if (const auto& camera = getScene ().getCamera (); !camera.isOrthogonal ()) {
	m_viewProjectionMatrix = camera.getProjection () * camera.getLookAt ();
	m_eyePosition = camera.getEye ();
    } else if ((system->m_particle.flags & 4) != 0) {
	m_viewProjectionMatrix = camera.getPerspectiveView ();
	const float distance = camera.getPerspectiveDistance ();
	m_eyePosition = glm::vec3 (0.0f, 0.0f, distance > 0.0f ? distance : 1000.0f);
    } else {
	// Orthographic projection from scene camera
	m_viewProjectionMatrix = getScene ().getCamera ().getProjection () * getScene ().getCamera ().getLookAt ();
	// For 2D/orthographic scenes the camera eye is at (0,0,0). The shader's
	// ComputeParticleTrailTangents uses cross(eyeDirection, velocity) to
	// compute the trail ribbon width. With eye at z=0 and particles at z=0,
	// eyeDirection is purely in XY — the cross product yields a Z-only vector
	// that is invisible under orthographic projection. Place the eye at z=1000
	// so the cross product produces a visible XY perpendicular direction.
	m_eyePosition = glm::vec3 (0.0f, 0.0f, 1000.0f);
    }
}

glm::vec2 CParticle::sheetPictureSize () const {
    const auto texture = getTexture ();
    const auto& frames = texture->getFrames ();

    if (!frames.empty ()) {
	return { frames.front ()->width1, frames.front ()->height1 };
    }

    return { static_cast<float> (texture->getTextureWidth (0)) / static_cast<float> (m_spritesheetCols),
	     static_cast<float> (texture->getTextureHeight (0)) / static_cast<float> (m_spritesheetRows) };
}

float CParticle::sheetWidth () const { return sheetPictureSize ().x * static_cast<float> (m_spritesheetCols); }

void CParticle::updateParticleRenderVars () {
    m_renderVar0 = m_useRopeRenderer && m_useTrailRenderer
	? glm::vec4 (0.0f)
	: glm::vec4 (m_trailLength, m_trailMaxLength, m_trailMinLength, 0.0f);

    if (m_spritesheetFrames > 0 && m_spritesheetCols > 0 && m_spritesheetRows > 0) {
	const auto texture = getTexture ();
	const glm::vec2 picture = sheetPictureSize ();
	const glm::vec2 whole (texture->getTextureWidth (0), texture->getTextureHeight (0));
	const glm::vec2 part = picture / whole;
	m_renderVar1 = glm::vec4 (part, static_cast<float> (m_spritesheetFrames), picture.y / picture.x);
	m_sheetResolution = glm::vec4 (
	    whole, picture * glm::vec2 (static_cast<float> (m_spritesheetCols), static_cast<float> (m_spritesheetRows))
	);
    } else {
	// No spritesheet - texture ratio is height/width
	float textureRatio = 1.0f;
	if (const auto texture = getTexture ()) {
	    float w = static_cast<float> (texture->getRealWidth ());
	    float h = static_cast<float> (texture->getRealHeight ());
	    if (w > 0.0f) {
		textureRatio = h / w;
	    }
	}
	m_renderVar1 = glm::vec4 (0.0f, 0.0f, 0.0f, textureRatio);
    }
}

void CParticle::appendSprites () {
    // Build vertex data in WP shader layout:
    // a_Position(3) + a_TexCoordVec4(uv.x, uv.y, rotZ, size)(4) + a_Color(4)
    //   + a_TexCoordVec4C1(vel.x, vel.y, vel.z, lifetime)(4) + a_TexCoordC2(rotX, rotY)(2) = 17 floats

    for (uint32_t i = 0; i < m_particleCount; i++) {
	const auto& p = m_particles[i];
	if (!p.alive) {
	    continue;
	}

	// Skip particles with invalid values
	if (!std::isfinite (p.position.x) || !std::isfinite (p.position.y) || !std::isfinite (p.position.z)
	    || !std::isfinite (p.size) || p.size <= 0.0f || p.size > 10000.0f) {
	    continue;
	}

	// Compute the lifetime value for the WP shader's ComputeSpriteFrame.
	// The shader computes: floor(frac(lifetime) * numFrames) to get current frame,
	// and frac(lifetime * numFrames) for the blend factor between frames.
	// We encode the CPU-computed p.frame (which accounts for sequenceMultiplier
	// and animation mode) into the lifetime value the shader expects.
	float lifetime = p.getLifetimePos ();

	if (m_spritesheetFrames > 0 && p.frame >= 0.0f) {
	    if (m_particle.animationMode == "randomframe") {
		// just inside of the picture, so it neither is the one before nor fades into the next one
		lifetime = (p.frame + 0.001f) / static_cast<float> (m_spritesheetFrames);
	    } else {
		// Encode frame index + fractional blend: shader reconstructs via
		// floor(lifetime * numFrames) = current frame,
		// frac(lifetime * numFrames) = blend toward next frame
		lifetime = p.frame / static_cast<float> (m_spritesheetFrames);
	    }
	}

	const auto first = static_cast<uint32_t> (m_vertices.size () / SPRITE_FLOATS_PER_VERTEX);
	const glm::vec3 position = p.position + m_offset;

	// bottom left, bottom right, top right and top left
	for (const auto& [u, v] : { std::pair (0.0f, 1.0f), { 1.0f, 1.0f }, { 1.0f, 0.0f }, { 0.0f, 0.0f } }) {
	    m_vertices.insert (
		m_vertices.end (),
		{
		    position.x,	  position.y,	position.z, // a_Position
		    u,		  v,		p.rotation.z, p.size, // a_TexCoordVec4
		    p.color.r,	  p.color.g,	p.color.b,    p.alpha, // a_Color
		    p.velocity.x, p.velocity.y, p.velocity.z, lifetime, // a_TexCoordVec4C1
		    p.rotation.x, p.rotation.y, // a_TexCoordC2
		}
	    );
	}

	m_indices.insert (m_indices.end (), { first, first + 1, first + 2, first + 2, first + 3, first });
    }
}

void CParticle::appendRope () {
    if (m_particleCount < 2) {
	return;
    }

    // Array is already in spawn order (oldest at index 0) thanks to order-preserving
    // compaction in update(). All particles in [0, m_particleCount) are alive.
    const uint32_t aliveCount = m_particleCount;

    // Build vertex data with Catmull-Rom spline subdivision.
    // Each segment between consecutive particles is subdivided into m_ropeSubdivision
    // sub-segments for smooth curves instead of harsh corners at particle positions.
    //
    // Rope vertex layout (26 floats per vertex, THICKFORMAT):
    // [0-3]   a_PositionVec4:   startPos.xyz, sizeStart
    // [4-7]   a_TexCoordVec4:   endPos.xyz, trailLength
    // [8-11]  a_TexCoordVec4C1: CP0.xyz, trailPosition
    // [12-15] a_TexCoordVec4C2: CP1.xyz, sizeEnd
    // [16-19] a_TexCoordVec4C3: colorEnd.rgba
    // [20-21] a_TexCoordC4:     uvs.xy
    // [22-25] a_Color:          colorStart.rgba

    const uint32_t numSegments = aliveCount - 1;
    const int subdivision = std::max (1, m_ropeSubdivision);

    // Catmull-Rom spline evaluation
    auto catmullRom = [] (const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
			  float t) -> glm::vec3 {
	float t2 = t * t, t3 = t2 * t;
	return 0.5f
	    * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
	       + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
    };

    // First pass: evaluate spline to get all interpolated points
    const uint32_t totalPoints = numSegments * subdivision + 1;
    // Store position, size, color (rgba) per point = 3 + 1 + 4 = 8 floats
    std::vector<glm::vec3> splinePositions (totalPoints);
    std::vector<float> splineSizes (totalPoints);
    std::vector<glm::vec4> splineColors (totalPoints); // rgba

    for (uint32_t i = 0; i < numSegments; i++) {
	const auto& p1 = m_particles[i];
	const auto& p2 = m_particles[i + 1];
	const auto& p0 = (i > 0) ? m_particles[i - 1] : p1;
	const auto& p3 = (i + 2 < aliveCount) ? m_particles[i + 2] : p2;

	for (int k = 0; k < subdivision; k++) {
	    float t = static_cast<float> (k) / static_cast<float> (subdivision);
	    uint32_t idx = i * subdivision + k;

	    splinePositions[idx] = catmullRom (p0.position, p1.position, p2.position, p3.position, t);
	    splineSizes[idx] = glm::mix (p1.size, p2.size, t);
	    splineColors[idx] = glm::mix (glm::vec4 (p1.color, p1.alpha), glm::vec4 (p2.color, p2.alpha), t);
	}
    }
    // Last point is the final particle
    {
	const auto& pLast = m_particles[aliveCount - 1];
	splinePositions[totalPoints - 1] = pLast.position;
	splineSizes[totalPoints - 1] = pLast.size;
	splineColors[totalPoints - 1] = glm::vec4 (pLast.color, pLast.alpha);
    }

    // Second pass: build quads from consecutive spline points.
    // The shader computes UV.v from trailPosition / (trailLength - 1), consuming
    // 1/(trailLength-1) of UV space per quad. Express trailLength and trailPosition
    // in sub-segment units so each sub-segment quad gets the correct UV slice.
    // UV scale divides the effective length, making UVs exceed [0,1] → texture repeats.
    const uint32_t totalSubSegments = totalPoints - 1;
    const float uvScale = (m_ropeUVScale > 0.0f) ? m_ropeUVScale : 1.0f;
    const float trailLength = static_cast<float> (totalSubSegments) / uvScale + 1.0f;
    const float usableLength = trailLength - 1.0f;

    // UV smoothing: distribute UV proportional to arc length instead of uniform index.
    // Per wiki: only when all particle lifetimes match and scrolling is disabled.
    const bool useSmoothing = m_ropeUVSmoothing && m_uniformLifetimes && !m_ropeUVScrolling;
    std::vector<float> cumulativeArcLength;
    float totalArcLength = 0.0f;

    if (useSmoothing) {
	cumulativeArcLength.resize (totalPoints, 0.0f);
	for (uint32_t i = 1; i < totalPoints; i++) {
	    totalArcLength += glm::distance (splinePositions[i], splinePositions[i - 1]);
	    cumulativeArcLength[i] = totalArcLength;
	}
    }

    // UV scrolling: shift UV along the rope over time (1 UV cycle per second)
    float scrollOffset = 0.0f;
    if (m_ropeUVScrolling && usableLength > 0.0f) {
	scrollOffset = std::fmod (static_cast<float> (g_Time), 10000.0f) * usableLength;
    }

    for (uint32_t s = 0; s < totalSubSegments; s++) {
	const glm::vec3& posStart = splinePositions[s];
	const glm::vec3& posEnd = splinePositions[s + 1];
	float sizeStart = splineSizes[s];
	float sizeEnd = splineSizes[s + 1];
	const glm::vec4& colorStart = splineColors[s];
	const glm::vec4& colorEnd = splineColors[s + 1];

	// Neighboring points for shader tangent computation (CP0/CP1)
	const glm::vec3& posPrev = (s > 0) ? splinePositions[s - 1] : posStart;
	const glm::vec3& posAfter = (s + 2 < totalPoints) ? splinePositions[s + 2] : posEnd;

	// Compute trailPosition for UV mapping
	float trailPosition;
	if (useSmoothing && totalArcLength > 0.0f) {
	    // Arc-length parameterization: map cumulative distance to sub-segment space
	    trailPosition = cumulativeArcLength[s] / totalArcLength * static_cast<float> (totalSubSegments);
	} else {
	    trailPosition = static_cast<float> (s);
	}
	trailPosition += scrollOffset;

	appendRopeQuad (
	    { posPrev, 0.0f, {} }, { posStart, sizeStart, colorStart }, { posEnd, sizeEnd, colorEnd }, { posAfter, 0.0f, {} },
	    trailLength, trailPosition
	);
    }
}

void CParticle::appendRopeQuad (
    const RopePoint& before, const RopePoint& start, const RopePoint& end, const RopePoint& after,
    const float trailLength, const float trailPosition
) {
    const auto first = static_cast<uint32_t> (m_vertices.size () / ROPE_FLOATS_PER_VERTEX);

    // Without a geometry shader, genericropeparticle draws all of the line on one side of the points, and one unit off.
    // Move them by half the width, and the neighbors so that the shader still gets the same directions
    const glm::vec3 eye = glm::mat3 (m_modelMatrixInverse) * m_orientationForward;
    const auto middle = [this, &eye] (const glm::vec3& point, const glm::vec3& direction, const float size) {
	const glm::vec3 right = glm::cross (eye, direction);
	const float length = glm::length (right);
	return point + m_offset + 1.0f - (length > 0.0f ? right / length * size : glm::vec3 (0.0f));
    };
    const glm::vec3 from = middle (start.position, end.position - before.position, start.size);
    const glm::vec3 to = middle (end.position, after.position - start.position, end.size);
    const glm::vec3 previous = to - (end.position - before.position);
    const glm::vec3 next = from + (after.position - start.position);

    // left and right at the start, then right and left at the end
    for (const auto& [u, v] : { std::pair (0.0f, 0.0f), { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } }) {
	m_vertices.insert (
	    m_vertices.end (),
	    {
		from.x,	   from.y,	from.z,	    start.size, // a_PositionVec4
		to.x,	       to.y,	    to.z,	trailLength, // a_TexCoordVec4
		previous.x,    previous.y,	previous.z, trailPosition, // a_TexCoordVec4C1
		next.x,	   next.y,	next.z,	    end.size, // a_TexCoordVec4C2
		end.color.r,	   end.color.g,	      end.color.b,	 end.color.a, // a_TexCoordVec4C3
		u,		   v, // a_TexCoordC4
		start.color.r,	   start.color.g,     start.color.b,	 start.color.a, // a_Color
	    }
	);
    }

    m_indices.insert (m_indices.end (), { first, first + 1, first + 2, first + 2, first + 3, first });
}

void CParticle::appendTrails () {
    const float interval = this->trailInterval ();
    const int parts = std::max (0, m_ropeSubdivision) + 1;
    std::vector<glm::vec3> places;
    std::vector<float> ages;
    std::vector<RopePoint> points;

    for (uint32_t i = 0; i < m_particleCount; i++) {
	const auto& p = m_particles[i];

	if (p.trail.empty () || p.size <= 0.0f || !std::isfinite (p.position.x + p.position.y + p.position.z)) {
	    continue;
	}

	// from the particle back to the oldest place it remembers
	places.assign (1, p.position);
	ages.assign (1, 0.0f);
	for (size_t k = p.trail.size (); k-- > 0;) {
	    const float age = p.trailTime + interval * static_cast<float> (p.trail.size () - 1 - k);
	    if (age > ages.back () + 0.0001f) {
		places.push_back (p.trail[k]);
		ages.push_back (age);
	    }
	}
	if (places.size () < 2) {
	    continue;
	}

	// how fast it was at each place, for a curve through all of them
	const auto speed = [&] (const size_t k) {
	    const size_t from = k > 0 ? k - 1 : k, to = std::min (k + 1, places.size () - 1);
	    return (places[to] - places[from]) / (ages[to] - ages[from]);
	};

	points.clear ();
	std::vector<float> pointAges;
	const glm::vec4 color (p.color, p.alpha);
	for (size_t k = 0; k + 1 < places.size (); k++) {
	    const float span = ages[k + 1] - ages[k];
	    const glm::vec3 leave = speed (k) * span, arrive = speed (k + 1) * span;

	    for (int part = 0; part < parts; part++) {
		const float t = static_cast<float> (part) / static_cast<float> (parts);
		const float t2 = t * t, t3 = t2 * t;

		points.push_back (
		    { places[k] * (2.0f * t3 - 3.0f * t2 + 1.0f) + leave * (t3 - 2.0f * t2 + t)
			  + places[k + 1] * (3.0f * t2 - 2.0f * t3) + arrive * (t3 - t2),
		      p.size, color }
		);
		pointAges.push_back (ages[k] + span * t);
	    }
	}
	points.push_back ({ places.back (), p.size, color });
	pointAges.push_back (ages.back ());

	// the texture goes from the particle to the end, and once the trail is complete it doesn't stretch anymore
	const float whole
	    = p.trail.size () < this->trailPlaces () ? ages.back () : std::max (ages.back (), m_trailLength);

	for (size_t k = 0; k + 1 < points.size (); k++) {
	    // the shader wants to know how many of these pieces fit into the trail, and which one this is, counted from
	    // one. Anything below that is a special case there, for a first piece that's still growing
	    const float pieces = whole / std::max (0.0001f, pointAges[k + 1] - pointAges[k]);
	    appendRopeQuad (
		points[k > 0 ? k - 1 : k], points[k], points[k + 1], points[std::min (k + 2, points.size () - 1)],
		pieces + 1.0f, pointAges[k] / whole * pieces + 1.0f
	    );
	}
    }
}

size_t CParticle::trailPlaces () const { return static_cast<size_t> (std::max (1, m_ropeSegments)); }

float CParticle::trailInterval () const { return std::max (0.001f, m_trailLength / static_cast<float> (trailPlaces ())); }

void CParticle::updateTrails (const float dt) {
    for (uint32_t i = 0; i < m_particleCount; i++) {
	auto& p = m_particles[i];

	p.trailTime += dt;
	if (p.trailTime >= this->trailInterval ()) {
	    if (p.trail.size () >= this->trailPlaces ()) {
		p.trail.erase (p.trail.begin ());
	    }
	    p.trail.push_back (p.position);
	    p.trailTime = 0.0f;
	}
    }
}

void CParticle::drawVertices () {
    m_activeIndexCount = static_cast<GLsizei> (m_indices.size ());
    if (m_activeIndexCount == 0) {
	return;
    }

#if !NDEBUG
    std::string str = "Particles ";
    str += this->getParticle ().name + " (" + std::to_string (this->getId ()) + ", " + this->getParticle ().particleFile
	+ ")";
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif

    // Upload vertex and index data
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBufferData (
	GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (m_vertices.size () * sizeof (float)),
	m_vertices.data (), GL_DYNAMIC_DRAW
    );

    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, m_ebo);
    glBufferData (
	GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr> (m_indices.size () * sizeof (uint32_t)), m_indices.data (),
	GL_DYNAMIC_DRAW
    );

    // For REFRACT: blit current scene content into the copy FBO before rendering
    if (m_hasRefract && m_refractFBO) {
	auto sceneFBO = getScene ().getFBO ();
	GLint w = static_cast<GLint> (sceneFBO->getRealWidth ());
	GLint h = static_cast<GLint> (sceneFBO->getRealHeight ());
	glBindFramebuffer (GL_READ_FRAMEBUFFER, sceneFBO->getFramebuffer ());
	glBindFramebuffer (GL_DRAW_FRAMEBUFFER, m_refractFBO->getFramebuffer ());
	glBlitFramebuffer (0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    // The shader's ComputeParticleTrailTangents produces a right vector with a Z component
    // (from cross(eyeDirection, velocity) where eyeDirection has XY offset from model transform).
    // For 2D/ortho particles at z≈0, the ortho near plane sits at ndc.z=-1 — any Z offset from
    // the right vector pushes vertices past the near plane, causing half the quad to be clipped.
    // GL_DEPTH_CLAMP prevents near/far clipping by clamping depth instead.
    glEnable (GL_DEPTH_CLAMP);

    // CPass::render() handles: FBO binding, texture setup, uniforms, blending, draw call, cleanup
    m_pass->render ();

    glDisable (GL_DEPTH_CLAMP);

#if !NDEBUG
    glPopDebugGroup ();
#endif
}
