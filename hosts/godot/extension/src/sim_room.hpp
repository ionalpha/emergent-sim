#pragma once

#include "rd_compute.hpp"
#include "sim/rigid_bodies.h"
#include "sim/characters.h"
#include "sim/heat.h"
#include "sim/scene.h"
#include "sim/sim.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/node_path.hpp>

#include <memory>
#include <vector>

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
    void set_gpu_check(bool on) { m_gpuCheck = on; }
    bool get_gpu_check() const { return m_gpuCheck; }
    void set_test_steps(int steps) { m_testSteps = steps; }
    int get_test_steps() const { return m_testSteps; }

    bool has_world() const { return m_world != nullptr; }

    // Inputs. `actor` is the acting character's id, 0 for the world itself.
    bool shake(double strength, int64_t actor);
    int64_t add_character(const godot::Vector3& feet);
    bool input_character(int64_t id, const godot::Vector2& move, double yaw, bool jump, bool sprint);

    // Reads. Empty dictionary when the id or world is invalid.
    godot::Dictionary character_state(int64_t id) const;
    godot::Dictionary raycast(const godot::Vector3& origin, const godot::Vector3& displacement, int64_t ignore) const;

    // Shows or hides the mesh mirroring an object (a first-person player hides their own body).
    void set_object_visible(int64_t id, bool visible);

    godot::String state_hash() const;
    int64_t step_count() const;

protected:
    static void _bind_methods();

private:
    void buildHeatSlice();
    void stepOnce();
    void syncObjects();
    void updateHeatSlice();
    void updateLabel();
    void runTest();
    void shutdown();

    godot::NodePath m_statusLabel;
    bool m_gpuCheck = true;
    int m_testSteps = 0;

    SimWorld* m_world = nullptr;
    std::unique_ptr<RdCompute> m_compute;
    SimHeatGpu* m_gpu = nullptr; // destroyed before m_compute
    godot::String m_gpuStatus = "off";
    std::int64_t m_mismatchStep = -1;

    std::vector<godot::Node3D*> m_objects; // one per sim object, by index
    std::vector<SimObjectId> m_objectIds;
    godot::Ref<godot::Image> m_heatImage;
    godot::Ref<godot::ImageTexture> m_heatTexture;
    int m_sliceY = 0;
    SimWorldDesc m_desc{}; // the description the world was created from; its scene pointer is null
    godot::Label* m_label = nullptr;
};
