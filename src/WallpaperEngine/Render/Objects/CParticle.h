#pragma once

#include "CRenderable.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Render/Objects/Effects/CPass.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

#include <functional>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <memory>
#include <random>
#include <vector>

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;

namespace WallpaperEngine::Render::Objects {

constexpr uint32_t DEFAULT_MAX_PARTICLES = 1000;

/**
 * Runtime particle instance state
 */
struct ParticleInstance {
    /** Different for every particle of a system, so that children can find theirs again */
    uint64_t id { 0 };

    // Position and movement
    glm::vec3 position { 0.0f };
    glm::vec3 velocity { 0.0f };
    glm::vec3 acceleration { 0.0f };

    // Rotation
    glm::vec3 rotation { 0.0f };
    glm::vec3 angularVelocity { 0.0f };
    glm::vec3 angularAcceleration { 0.0f };

    // Visual properties
    glm::vec3 color { 1.0f };
    /** The color it would have without the one of the layer */
    glm::vec3 ownColor { 1.0f };
    float alpha { 1.0f };
    float size { 20.0f };
    float frame { 0.0f }; // Current animation frame

    // Lifetime
    float lifetime { 1.0f }; // Total lifetime in seconds
    float age { 0.0f }; // Current age in seconds

    // Oscillator state (per-particle random values)
    // base is updated by alphafade/sizechange operators so oscillation combines properly
    struct {
	float frequency { 0.0f };
	float scale { 1.0f };
	float phase { 0.0f };
	float base { 1.0f };
	bool initialized { false };
    } oscillateAlpha, oscillateSize;

    struct {
	glm::vec3 frequency { 0.0f };
	glm::vec3 scale { 1.0f };
	glm::vec3 phase { 0.0f };
	bool initialized { false };
    } oscillatePosition;

    // Initial values for resets/multipliers
    struct {
	glm::vec3 color { 1.0f };
	float alpha { 1.0f };
	float size { 20.0f };
	float lifetime { 1.0f };
    } initial;

    /** For trails: where it was, the newest last, and how long ago that was */
    std::vector<glm::vec3> trail {};
    float trailTime { 0.0f };

    bool alive { false };

    // Get normalized lifetime position (0.0 to 1.0)
    float getLifetimePos () const { return lifetime > 0.0f ? (age / lifetime) : 1.0f; }

    /** @param ahead Whether it still will be after that many seconds */
    bool isAlive (const float ahead = 0.0f) const { return alive && age + ahead < lifetime; }
};

/**
 * Control point runtime data
 */
struct ControlPointData {
    glm::vec3 position { 0.0f };
    glm::vec3 offset { 0.0f };
    bool linkMouse { false };
    bool worldSpace { false };
};

/** Where turbulence pushes something, places are multiplied with its scale. It's stronger in some places than in others
 */
glm::vec3 turbulencePush (const glm::vec3& place);

/**
 * Where a particle of a round emitter appears. Measured with scenes of our own, see docs/origin: a point in a ball is
 * made flat by the directions first, and is then moved away from the middle by the smallest distance.
 */
glm::vec3 placeInSphere (const glm::vec3& point, const glm::vec3& directions, float nearest, float furthest);

/**
 * How far a sequence of particles is, from 0 to 1. It starts again after the end, or goes back with mirror
 */
float sequencePart (unsigned int index, float count, bool mirror);

struct RingPlace {
    glm::vec3 position { 0.0f };
    glm::vec3 velocity { 0.0f };
};

/**
 * Puts something on the ring around an axis that it's away from, y upwards
 *
 * @param from Where it is, seen from the middle
 * @param turn Where on the ring, 1 is once around
 * @param speed Around the ring, outwards, and along the axis
 */
RingPlace placeOnRing (const glm::vec3& from, const glm::vec3& axis, float turn, const glm::vec3& speed);

/** How much of something is left with this sound: 0 is nothing, 1 all of it, which is also what's without sound options
 */
float soundFactor (const SoundResponse& response, const Audio::Bands& bands);

/**
 * When an emitter makes new particles, and how many
 */
struct EmissionTimer {
    explicit EmissionTimer (const ParticleEmitter& settings) : emitter (settings), delay (settings.delay) { }

    /**
     * Neither factor counts for those that come all at once
     *
     * @param countFactor how many more or fewer the layer wants
     * @param rateFactor how many of them the sound lets through
     */
    uint32_t advance (std::mt19937& rng, float dt, float countFactor, float rateFactor = 1.0f);

    ParticleEmitter emitter;
    float delay;
    float running { 0.0f };
    /** How many should have appeared by now, but haven't */
    float due { 0.0f };
    float periodic { 0.0f };
    float periodicDuration { 0.0f };
    float periodicDelay { 0.0f };
    bool emitting { false };
    bool burst { false };
};

/**
 * Particle emitter function
 */
using EmitterFunc = std::function<void (std::vector<ParticleInstance>&, uint32_t&, float)>;

/**
 * Particle initializer function
 */
using InitializerFunc = std::function<void (ParticleInstance&)>;

/**
 * Particle operator function
 */
using OperatorFunc = std::function<
    void (std::vector<ParticleInstance>&, uint32_t, const std::vector<ControlPointData>&, float, float)>;

/**
 * One running copy of a particle system. Layers have a single one, children have one for each particle they belong to
 */
struct ParticleSystemCopy {
    std::vector<ParticleInstance> particles {};
    uint32_t count { 0 };
    std::vector<EmitterFunc> emitters {};
    double clock { 0.0 };
    /** Where it is, on top of what all copies have in common */
    glm::vec3 offset { 0.0f };
    bool emitting { true };
    uint64_t id { 0 };
    /** The particle it belongs to, and the copy of the parent system that one is in */
    uint64_t particle { 0 };
    uint64_t parentCopy { 0 };
};

class CParticle final : public CRenderable, public Scripting::ScriptableObject {
    friend CObject;

public:
    /**
     * @param parent the system this is a child of
     * @param child how it belongs to the parent
     */
    CParticle (
	Wallpapers::CScene& scene, const Particle& particle, CParticle* parent = nullptr,
	const ParticleChild* child = nullptr
    );
    ~CParticle ();

    void setup () override;
    void render () override;
    void update (float dt);

    [[nodiscard]] const Particle& getParticle () const;

    // for scripts, see IParticleSystem in the documentation
    /** Makes new particles again, from the start if it was stopped */
    /** The time before the first frame passes now, if it hasn't yet */
    void start ();
    void play ();
    /** Makes no more particles, those that are there go on */
    void pause ();
    /** Same, but removes them as well */
    void stop ();
    [[nodiscard]] bool isPlaying () const;
    /** Makes this many at once, even if it doesn't play */
    void emitParticles (uint32_t count);
    [[nodiscard]] float getSoundFactor (const SoundResponse& response) const;
    [[nodiscard]] const ParticleInstanceOverride& getInstance () const;
    [[nodiscard]] const glm::vec3& getPointOffset (int point) const;
    void setPointOffset (int point, const glm::vec3& offset);

    [[nodiscard]] const float& getBrightness () const override;
    [[nodiscard]] const float& getUserAlpha () const override;
    [[nodiscard]] const float& getAlpha () const override;
    [[nodiscard]] const glm::vec3& getColor () const override;
    [[nodiscard]] glm::vec4 getColor4 () const override;
    [[nodiscard]] const glm::vec3& getCompositeColor () const override;

    // World-space TRS matrix (translation from origin, then Z/Y/X rotation, then scale) — see
    // updateMatrices(). Does NOT walk the parent chain, so it's only a true world matrix when
    // this object is unparented; callers (ILayer.getTransformMatrix()) must check that themselves.
    [[nodiscard]] const glm::mat4& getModelMatrix () const { return m_modelMatrix; }

protected:
    /** Lets the time pass that the system has already been there when it appears */
    void simulateStart ();
    /** The color of new particles, before their own initializers */
    [[nodiscard]] glm::vec3 spawnColor () const;
    [[nodiscard]] bool hasLayerColor () const;
    /** The color of the layer as it was set */
    [[nodiscard]] glm::vec3 layerColor () const;

    void setupEmitters ();
    void setupInitializers ();
    void setupOperators ();

    // Emitter creators
    EmitterFunc createBoxEmitter (const ParticleEmitter& emitter);
    EmitterFunc createSphereEmitter (const ParticleEmitter& emitter);

    // Initializer creators
    InitializerFunc createColorRandomInitializer (const ColorRandomInitializer& init);
    InitializerFunc createSizeRandomInitializer (const SizeRandomInitializer& init);
    InitializerFunc createAlphaRandomInitializer (const AlphaRandomInitializer& init);
    InitializerFunc createLifetimeRandomInitializer (const LifetimeRandomInitializer& init);
    InitializerFunc createVelocityRandomInitializer (const VelocityRandomInitializer& init);
    InitializerFunc createRotationRandomInitializer (const RotationRandomInitializer& init);
    InitializerFunc createAngularVelocityRandomInitializer (const AngularVelocityRandomInitializer& init);
    InitializerFunc createTurbulentVelocityRandomInitializer (const TurbulentVelocityRandomInitializer& init);
    InitializerFunc
    createMapSequenceAroundControlPointInitializer (const MapSequenceAroundControlPointInitializer& init);

    // Operator creators
    OperatorFunc createMovementOperator (const MovementOperator& op);
    OperatorFunc createAngularMovementOperator (const AngularMovementOperator& op);
    OperatorFunc createAlphaFadeOperator (const AlphaFadeOperator& op);
    OperatorFunc createSizeChangeOperator (const SizeChangeOperator& op);
    OperatorFunc createAlphaChangeOperator (const AlphaChangeOperator& op);
    OperatorFunc createColorChangeOperator (const ColorChangeOperator& op);
    OperatorFunc createTurbulenceOperator (const TurbulenceOperator& op);
    OperatorFunc createVortexOperator (const VortexOperator& op);
    OperatorFunc createControlPointAttractOperator (const ControlPointAttractOperator& op);
    OperatorFunc createOscillateAlphaOperator (const OscillateAlphaOperator& op);
    OperatorFunc createOscillateSizeOperator (const OscillateSizeOperator& op);
    OperatorFunc createOscillatePositionOperator (const OscillatePositionOperator& op);

    /** Moves the particles of the current copy */
    void simulate (float dt);
    /** Makes room of those whose time is over that many seconds from now */
    void removeDead (float ahead);
    [[nodiscard]] bool isPaused () const;
    void removeParticles ();
    void updateControlPoints ();
    /** @return Whether particles that appear at this point have to wait, because it follows a mouse that is switched
     * off */
    [[nodiscard]] bool needsMouse (int point) const;
    /** Takes over the offsets that the layer has for its points */
    void overridePoints ();
    /** Where a point is for the particles, unless it follows the mouse */
    void placePoint (ControlPointData& point) const;
    /** Lets time pass for all copies of a child, after its parent */
    void updateChild (float dt);
    void updateChildren (float dt);
    /** A new copy for something that happened in the parent, unless there are too many already */
    void addCopy (uint64_t particle, uint64_t parentCopy, const glm::vec3& place);
    void moveCopy (ParticleSystemCopy& copy, const glm::vec3& place) const;
    /** Exchanges the current copy with that one. The same call again changes back */
    void exchange (ParticleSystemCopy& copy);
    /** From the parent's coordinates to an offset for one of our copies */
    [[nodiscard]] glm::vec3 fromParent (const glm::vec3& place) const;

    // Rendering
    /** These collect what has to be drawn for the current copy */
    void appendParticles ();
    void appendSprites ();
    /** A line from each particle to the next one */
    void appendRope ();
    /** A line along the way each particle came */
    void appendTrails ();
    /** Draws all copies at once, and then the children on top */
    void renderParticles ();
    void drawVertices ();
    void updateTrails (float dt);
    /** How many earlier places a trail goes through, and how many seconds are between them */
    [[nodiscard]] size_t trailPlaces () const;
    [[nodiscard]] float trailInterval () const;

    struct RopePoint {
	glm::vec3 position;
	float size;
	glm::vec4 color;
    };

    /** The texture coordinates come from the last two, see genericropeparticle */
    void appendRopeQuad (
	const RopePoint& before, const RopePoint& start, const RopePoint& end, const RopePoint& after,
	float trailLength, float trailPosition
    );
    void setupPass ();
    void setupGeometryCallbacks ();
    void setupParticleUniforms ();
    void updateMatrices ();
    void updateModelMatrix ();
    void updateParticleViewProjection ();
    void updateParticleRenderVars ();

private:
    const Particle& m_particle;
    CParticle* m_parent;
    const ParticleChild* m_child;
    /** What the layer changes. It's the same for all children */
    const ParticleInstanceOverride& m_override;

    std::vector<std::unique_ptr<CParticle>> m_children;
    /** Only for children. The members below belong to the one that's currently calculated */
    std::vector<ParticleSystemCopy> m_copies;
    glm::vec3 m_offset { 0.0f };
    uint64_t m_copy { 0 };
    bool m_emitting { true };
    /** Only for the layer itself, its children go by it */
    bool m_paused { false };
    bool m_stopped { false };
    /** How many the next step makes at once because a script wants them */
    uint32_t m_requested { 0 };
    /** What the layer's color is compared with if particles don't have one of their own */
    glm::vec3 m_firstColor { 1.0f };
    uint64_t m_lastId { 0 };
    /** After this many seconds no copy makes new particles anymore */
    float m_lastEmission { 0.0f };

    /** What happened since the children were updated, in the coordinates all copies have in common */
    struct Event {
	uint64_t particle;
	uint64_t copy;
	glm::vec3 place;
    };
    std::vector<Event> m_born;
    std::vector<Event> m_died;
    std::vector<Event> m_created;

    std::vector<ParticleInstance> m_particles;
    uint32_t m_particleCount { 0 };
    uint32_t m_maxParticles { DEFAULT_MAX_PARTICLES };

    std::vector<EmitterFunc> m_emitters;
    std::vector<InitializerFunc> m_initializers;
    std::vector<OperatorFunc> m_operators;

    std::vector<ControlPointData> m_controlPoints = std::vector<ControlPointData> (8);

    std::vector<float> m_vertices;
    std::vector<uint32_t> m_indices;

    double m_time { 0.0 };
    /** Time for the particles, which can pass faster or slower */
    double m_clock { 0.0 };
    bool m_started { false };

    // CPass-based rendering
    Effects::CPass* m_pass { nullptr };
    std::unique_ptr<ImageEffectPassOverride> m_passOverride;
    std::shared_ptr<FBOProvider> m_passFBOProvider;
    TextureMap m_passBinds;
    GLsizei m_activeIndexCount { 0 };

    // REFRACT support: copy of scene FBO to avoid read-write conflict
    bool m_hasRefract { false };
    std::shared_ptr<CFBO> m_refractFBO;

    // OpenGL buffers
    GLuint m_vao { 0 };
    GLuint m_vbo { 0 };
    GLuint m_ebo { 0 };
    GLint m_prevVAO { 0 };

    // Particle-specific uniform data (stored here, pointed to by CPass)
    glm::mat4 m_modelMatrix { 1.0f };
    glm::mat4 m_modelMatrixInverse { 1.0f };
    glm::mat4 m_mvpMatrix { 1.0f };
    glm::mat4 m_mvpMatrixInverse { 1.0f };
    glm::mat4 m_viewProjectionMatrix { 1.0f };
    glm::vec3 m_orientationUp { 0.0f, -1.0f, 0.0f };
    glm::vec3 m_orientationRight { 1.0f, 0.0f, 0.0f };
    glm::vec3 m_orientationForward { 0.0f, 0.0f, 1.0f };
    glm::vec3 m_viewUp { 0.0f, -1.0f, 0.0f };
    glm::vec3 m_viewRight { 1.0f, 0.0f, 0.0f };
    glm::vec3 m_eyePosition { 0.0f, 0.0f, 1000.0f };
    glm::vec4 m_renderVar0 { 0.0f };
    glm::vec4 m_renderVar1 { 0.0f };

    // Spritesheet animation data
    int m_spritesheetCols { 0 };
    int m_spritesheetRows { 0 };
    int m_spritesheetFrames { 0 };
    glm::vec4 m_sheetResolution = {};
    /** In pixels of the texture */
    [[nodiscard]] glm::vec2 sheetPictureSize () const;
    [[nodiscard]] float sheetWidth () const;

    // Material shader constants
    float m_overbright { 1.0f };
    float m_refractAmount { 0.05f }; // Default from shader annotation

    // Renderer configuration
    bool m_useTrailRenderer { false };
    float m_trailLength { 0.05f };
    float m_trailMaxLength { 10.0f };
    float m_trailMinLength { 0.0f };
    // Rope renderer (rope + ropetrail both use genericropeparticle shader)
    bool m_useRopeRenderer { false };
    int m_ropeSubdivision { 4 }; // Catmull-Rom subdivisions between points (smoothing)
    int m_ropeSegments { 4 }; // ropetrail: historical position snapshots per particle
    float m_ropeUVScale { 1.0f };
    bool m_ropeUVScrolling { false };
    bool m_ropeUVSmoothing { true }; // rope only
    bool m_uniformLifetimes { false }; // true when lifetime min==max (enables UV smoothing)

    // Per-vertex float counts for different renderer types
    static constexpr int SPRITE_FLOATS_PER_VERTEX = 17;
    static constexpr int ROPE_FLOATS_PER_VERTEX = 26;

    // Transformed origin (screen space to centered space conversion)
    glm::vec3 m_transformedOrigin { 0.0f };

    // Random number generator
    std::mt19937 m_rng;

    bool m_initialized { false };
};
} // namespace WallpaperEngine::Render::Objects
