#pragma once

#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/fog_material.hpp>
#include <godot_cpp/classes/fog_volume.hpp>
#include <godot_cpp/classes/gpu_particles3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/particle_process_material.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>

#include <string>

class SimRoom;

// The steam over a boiling vessel. Derived state: it reads the world's measurements (how fast the
// vessel is giving water to the air, how warm its water is, how close the room air is to
// saturation) and draws. It never writes simulation state and adds no water mass. Every mapping
// from a reading to a look is in look/steam.json (format in look/README.md).
//
// When the simulation later supplies a droplet field, only density() changes source: the fog
// volume, the lighting and the particles stay.
class SteamPlume : public godot::Node3D
{
    GDCLASS(SteamPlume, godot::Node3D)

public:
    // Reads look/steam.json, finds the vessel and builds the nodes. False (and nothing drawn) if the
    // file is missing or refused; the error names the field.
    bool configure(SimRoom* room);

    // The pan and the hob are drawn here from procedural meshes sized from their prop files (visual
    // only: the simulation uses the collision shapes in content/props). See look/README.md.

    void _physics_process(double delta) override;
    void _process(double delta) override;

    // The drawn intensity 0..1 and the room humidity 0..1, for tests and tooling.
    double get_intensity() const { return m_intensity; }
    double get_humidity() const { return m_humidity; }
    bool get_uses_fog_volume() const { return m_fogVolume != nullptr; }

protected:
    static void _bind_methods();

private:
    struct Look;
    bool load(Look& look);
    void build();
    void sample();
    void apply();

    SimRoom* m_room = nullptr;
    std::string m_propId;
    godot::Vector3 m_openingAt;
    godot::Vector3 m_openingDir = godot::Vector3(0, 1, 0);
    double m_capacityG = 0.0;

    // The mappings, copied out of the look file.
    struct Look
    {
        double fullRate = 10, smoothing = 45, warmStartC = 55, warmMax = 0.18;
        double persistStart = 100, persistFull = 900, lifeDry = 0.9, lifeSat = 3.6;
        double spreadDry = 0.7, spreadSat = 1.7, alphaDry = 0.4, alphaSat = 1.0;
        int particles = 220;
        double emitRadius = 0.07, rise = 0.32, riseRandom = 0.5, buoyancy = 0.1, damping = 0.35;
        double turbStrength = 0.55, turbScale = 1.6, sizeStart = 0.04, sizeEnd = 0.3, opacity = 0.2;
        godot::Color colour = godot::Color(0.96f, 0.97f, 1.0f);
        double fogRadius = 0.28, fogHeight = 0.6, fogLift = 0.28, fogDensity = 3.0, fogEdge = 0.35;
        godot::Color fogAlbedo = godot::Color(0.95f, 0.96f, 1.0f);
        double hazeStart = 250, hazeGain = 0.06;
        double waterDensity = 1.0, waterRoughness = 0.03;
        godot::Color waterColour = godot::Color(0.18f, 0.24f, 0.3f, 0.8f);
        double wall = 0.006, floorThickness = 0.0025, lipOver = 0.0015, lipHeight = 0.003;
        double handleLength = 0.17, handleWidth = 0.024, handleHeight = 0.012;
        double metalRoughness = 0.3, metallic = 0.9;
        godot::Color metalColour = godot::Color(0.78f, 0.79f, 0.82f);
        godot::Color handleColour = godot::Color(0.05f, 0.05f, 0.055f);
        double ringInner = 0.115, ringOuter = 0.135, glowEnergy = 4.0, glowSteps = 40;
        double lightEnergy = 0.6, lightRange = 0.5;
        godot::Color glowColour = godot::Color(1.0f, 0.32f, 0.08f);
        godot::Color ringOff = godot::Color(0.06f, 0.06f, 0.07f);
        int bubbles = 70;
        double bubbleSize = 0.007, bubbleLife = 0.5, bubbleRise = 0.05, bubbleOpacity = 0.7;
        int fbParticles = 320;
        double fbSize = 1.4, fbOpacity = 1.5, fbHaze = 0.03;
    };
    Look m_look;

    bool m_forwardPlus = true;
    bool m_hasVessel = false;
    uint64_t m_lastStep = ~0ull;
    double m_intensity = 0.0;
    double m_humidity = 0.0;
    double m_waterFull = 0.0; // most water seen in the vessel, mg: the full end of the level
    double m_waterNow = 0.0;
    bool m_boiling = false;
    double m_lifeApplied = -1.0;
    double m_glow = 0.0; // 0 off to 1 fully lit, eased per simulation step
    godot::Vector3 m_panHalf = godot::Vector3(0.1f, 0.0075f, 0.1f);
    godot::Vector3 m_hobHalf = godot::Vector3(0.2f, 0.01f, 0.2f);
    double m_innerAreaM2 = 0.03;
    godot::Basis m_aimLocal;
    godot::Node3D* m_panDecor = nullptr; // the drawn pan, placed at the simulated one each frame
    godot::Node3D* m_hobDecor = nullptr;
    godot::MeshInstance3D* m_ring = nullptr;
    godot::OmniLight3D* m_hobLight = nullptr;
    godot::Ref<godot::StandardMaterial3D> m_ringMaterial;

    godot::GPUParticles3D* m_steam = nullptr;
    godot::GPUParticles3D* m_bubbles = nullptr;
    godot::FogVolume* m_fogVolume = nullptr;
    godot::Ref<godot::FogMaterial> m_fogMaterial;
    godot::Ref<godot::StandardMaterial3D> m_steamMaterial;
    godot::Ref<godot::ParticleProcessMaterial> m_steamProcess;
    godot::MeshInstance3D* m_water = nullptr;
    godot::Ref<godot::Environment> m_environment;
    double m_baseFogDensity = 0.0;
};
