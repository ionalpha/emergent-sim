#pragma once

#include "rd_compute.hpp"
#include "sim/rigid_bodies.h"
#include "sim/characters.h"
#include "sim/heat.h"
#include "sim/heater.h"
#include "sim/scene.h"
#include "sim/sim.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <map>
#include <memory>
#include <string>
#include <vector>

// A prop's `light` block (content/props/README.md). Only the host reads it.
struct SimRoomLight
{
    godot::Color colour;
    float energy = 0.0f;
    float range = 1.0f;
    godot::Vector3 offset;
    bool followsTemperature = false;
};

// The room. Owns a SimWorld and steps it once per physics tick, mirrors every object in the world
// as a mesh (whichever system moves it), and shows one horizontal slice of the heat field. With
// gpu_check on, the GPU kernel runs alongside and every step is compared byte for byte with the
// CPU result.
//
// Players talk to the world through this node: PlayerView adds a character and queues its input
// before each step. Inputs queued during a physics tick are applied by that tick's step, so a
// PlayerView must run its physics process first (it sets a lower priority).
//
// With test_steps > 0 the node runs that many steps in _ready and quits: exit code 0 if the GPU
// matched the CPU on every step, 1 on the first mismatch, 77 if there is no compute device.
class SimRoom : public godot::Node3D
{
    GDCLASS(SimRoom, godot::Node3D)

public:
    SimRoom() = default;
    ~SimRoom() override;

    void _ready() override;
    void _physics_process(double delta) override;
    void _exit_tree() override;

    void set_status_label(const godot::NodePath& path) { m_statusLabel = path; }
    godot::NodePath get_status_label() const { return m_statusLabel; }
    // The id of the file scene (content/scenes/<id>/scene.json) to run. `-- --scene <id>` on the
    // command line overrides it. Ignored when scene_path names a bundle.
    void set_scene_id(const godot::String& id) { m_sceneId = id; }
    godot::String get_scene_id() const { return m_sceneId; }
    void set_gpu_check(bool on) { m_gpuCheck = on; }
    bool get_gpu_check() const { return m_gpuCheck; }
    void set_test_steps(int steps) { m_testSteps = steps; }
    int get_test_steps() const { return m_testSteps; }

    void set_scene_path(const godot::String& path) { m_scenePath = path; }
    godot::String get_scene_path() const { return m_scenePath; }
    void set_test_causality(bool on) { m_testCausality = on; }
    bool get_test_causality() const { return m_testCausality; }

    bool has_world() const { return m_world != nullptr; }

    // Inputs. `actor` is the acting character's id, 0 for the world itself.
    bool shake(double strength, int64_t actor);
    int64_t add_character(const godot::Vector3& feet);
    bool input_grip(int64_t id, const godot::Vector3& aim, int32_t command);
    bool input_character(int64_t id, const godot::Vector2& move, double yaw, bool jump, bool sprint);

    // Reads. Empty dictionary when the id or world is invalid.
    godot::Dictionary character_state(int64_t id) const;
    godot::Dictionary raycast(const godot::Vector3& origin, const godot::Vector3& displacement, int64_t ignore) const;

    // Queues a wipe by a character: the nearest towel takes water off wet panes within reach.
    // False if nothing was queued (not a character, or no towel and wet pane in reach).
    bool wipe(int64_t actor);

    // Switches the hob nearest to the acting character: queues an input, nothing else. Whether the
    // character is within reach is decided by the step. False if nothing was queued.
    bool toggle_hob(int64_t actor);
    bool input_hob(int64_t actor, bool on);
    // 1 on, 0 off, -1 if the room has no hob.
    int hob_state() const;

    // Pulls the plug nearest to the acting character, or seats it if it is out: queues an input,
    // nothing else. Reach and how near the plug is to its socket are decided by the step. False if
    // nothing was queued (not a character, or the room has no cables).
    bool toggle_plug(int64_t actor);
    // 1 if the room's first cable is plugged in, 2 while its plug is carried to the socket, 0 if
    // out, -1 if the room has none.
    int plug_state() const;

    // Read-only views for presentation. measure returns the exact integer reading for a
    // sim_world_measure key, or INT64_MIN if unknown. prop_transform is where the first object made
    // from this prop is drawn (empty dictionary if there is none).
    int64_t measure(const godot::String& key) const;
    godot::Dictionary prop_transform(const godot::String& prop) const;
    // The node that draws the first object made from this prop (null if none). Presentation code may
    // replace its mesh with a drawing of its own; it never touches the simulated object.
    godot::Node3D* prop_node(const godot::String& prop) const;

    // The bounded causality inspector: exact measurements, the last transfers with the reason for
    // each, and the fault if the world stopped. Reading it never changes the simulation.
    godot::Dictionary measurements() const;
    godot::String inspector_text() const;
    void toggle_inspector();
    bool world_ok() const;
    bool toggle_tank(int actor);
    godot::PackedVector3Array curtain_points(int index, bool skip_sleeping) const;
    godot::PackedFloat32Array dust_instances(int budget) const;
    godot::String fault_text() const;
    godot::String scene_error() const { return m_sceneError; }

    // Shows or hides the mesh mirroring an object (a first-person player hides their own body).
    void set_object_visible(int64_t id, bool visible);

    // The translucent heat slice is a debug view: it starts hidden and is not redrawn while hidden.
    void set_heat_overlay(bool on);
    bool get_heat_overlay() const;

    godot::String state_hash() const;
    godot::Vector3 air_velocity(godot::Vector3 point) const;
    godot::Dictionary fan_pose(int index) const;
    godot::Dictionary air_wake(int index) const;
    godot::PackedByteArray floor_film() const;
    int64_t step_count() const;

protected:
    static void _bind_methods();

private:
    bool loadOverlayRange();
    void buildHeatSlice();
    void stepOnce();
    void syncObjects();
    void updateLights();
    void updateHeatSlice();
    void updateLabel();
    void runTest();
    void runCausalityTest();
    bool createWorld();
    void sampleTrace();
    void shutdown();

    godot::NodePath m_statusLabel;
    godot::String m_sceneId = "room";
    // Lights by prop id, read from the prop files beside the scene. A light is made for every
    // object whose prop has an entry, and moves with the object.
    std::map<std::string, SimRoomLight> m_lightSpecs;
    struct LitObject
    {
        godot::OmniLight3D* light = nullptr;
        godot::String temperatureKey; // sim_world_measure key for the prop's temperature
        float energy = 0.0f;
        bool followsTemperature = false;
    };
    std::vector<LitObject> m_lit;
    bool m_gpuCheck = true;
    int m_testSteps = 0;

    godot::String m_scenePath; // empty: the file-based room from content/; else a bundle such as res://content/water_room/bundle.json
    bool m_testCausality = false;
    godot::String m_sceneError; // empty when the room came from the scene file
    bool m_faultReported = false;
    std::vector<godot::String> m_trace; // newest last, at most kTraceLines
    uint64_t m_lastSampledStep = 0;
    godot::CanvasLayer* m_inspectorLayer = nullptr;
    godot::Label* m_inspector = nullptr;
    int m_cellsX = 0, m_cellsZ = 0;
    float m_cellSize = 0.25f;

    SimWorld* m_world = nullptr;
    std::unique_ptr<RdCompute> m_compute;
    SimHeatGpu* m_gpu = nullptr; // destroyed before m_compute
    godot::String m_gpuStatus = "off";
    std::int64_t m_mismatchStep = -1;

    std::vector<godot::Node3D*> m_objects; // one per sim object, by index
    std::vector<SimObjectId> m_objectIds;
    godot::Ref<godot::Image> m_heatImage;
    godot::Ref<godot::ImageTexture> m_heatTexture;
    godot::MeshInstance3D* m_slice = nullptr;
    int m_sliceY = 0;
    float m_overlayColdC = 0.0f; // drawn blue, from look/heat_overlay.json
    float m_overlayHotC = 1.0f;  // drawn red
    godot::Label* m_label = nullptr;
};
