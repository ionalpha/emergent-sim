#include "sim_room.hpp"
#include "sim/air.h"
#include "sim/particles.h"
#include "sim/moisture.h"
#include "sim/rigid_bodies.h"

#include "room_look.hpp"
#include "steam_plume.hpp"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/capsule_mesh.hpp>
#include <godot_cpp/classes/cylinder_mesh.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/plane_mesh.hpp>
#include <godot_cpp/classes/sphere_mesh.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <climits>
#include <array>
#include <cmath>

using namespace godot;

namespace
{
Color heatColor(int32_t cell, float coldC, float hotC)
{
    const float c = static_cast<float>(cell) / static_cast<float>(SIM_FIXED_ONE);
    const float t = std::clamp((c - coldC) / (hotC - coldC), 0.0f, 1.0f);
    return Color(0.15f, 0.25f, 0.9f).lerp(Color(1.0f, 0.15f, 0.05f), t);
}

constexpr size_t kTraceLines = 10;

// The four per-step transfers the world reports, and why each one happens.
struct TransferKey
{
    const char* key;
    const char* why;
};
constexpr TransferKey kTransfers[] = {
    {"evaporated_mg", "a wet surface was warm enough to give water to the air as vapour"},
    {"condensed_mg", "vapour in the air met a cold pane and turned to water on it"},
    {"wiped_mg", "a wipe took water off a wet pane"},
    {"absorbed_mg", "a towel soaked up water it touched"},
};

constexpr int64_t kUnknown = INT64_MIN;

String amount(int64_t v)
{
    return v == kUnknown ? String("n/a") : String::num_int64(v);
}

String hex64(uint64_t v)
{
    return String::num_uint64(v, 16).lpad(16, "0");
}

// Every prop.json under content/, parsed, by id.
using PropFiles = std::map<std::string, Dictionary>;

// The `light` aspect a prop ends up with: its own, or the nearest one along its `extends` chain,
// the same rule the simulation uses (a prop's block replaces the whole block of the same name from
// its base). Null when the prop has none. The simulation has already refused missing bases and
// cycles; the depth cap only keeps a bad file from hanging the host.
Variant lightAspect(const PropFiles& props, std::string id)
{
    for (int depth = 0; depth < 64; ++depth)
    {
        const auto found = props.find(id);
        if (found == props.end())
            return Variant();
        const Dictionary& prop = found->second;
        if (prop.has("aspects") && prop["aspects"].get_type() == Variant::DICTIONARY)
        {
            const Dictionary aspects = prop["aspects"];
            if (aspects.has("light"))
                return aspects["light"];
        }
        if (!prop.has("extends"))
            return Variant();
        id = String(prop["extends"]).utf8().get_data();
    }
    return Variant();
}

// The `light` aspect of prop `id`, if it has one. The simulation has already validated it when it
// loaded the scene; this only reads the numbers the host draws with, and skips what is not well
// formed.
void readLight(const PropFiles& props, const std::string& id, std::map<std::string, SimRoomLight>& lights)
{
    const Variant aspect = lightAspect(props, id);
    if (aspect.get_type() != Variant::DICTIONARY)
        return;
    const Dictionary block = aspect;
    const auto vec3 = [](const Variant& v, Vector3& out) {
        if (v.get_type() != Variant::ARRAY)
            return false;
        const Array a = v;
        if (a.size() != 3)
            return false;
        out = Vector3(static_cast<float>(double(a[0])), static_cast<float>(double(a[1])),
                      static_cast<float>(double(a[2])));
        return true;
    };
    Vector3 colour;
    if (!vec3(block.get("colour", Variant()), colour))
        return;
    SimRoomLight light;
    light.colour = Color(colour.x, colour.y, colour.z);
    light.energy = static_cast<float>(double(block.get("energy", 0.0)));
    light.range = static_cast<float>(double(block.get("range", 1.0)));
    vec3(block.get("offset", Variant()), light.offset);
    light.followsTemperature = bool(block.get("follows_temperature", false));
    lights[id] = light;
}

// Every scene.json, prop.json and material.json under `dir`, read into `files` (path order).
// The simulation never opens a file; this host reads them and hands over the bytes. Prop files are
// also kept parsed, so the host can read the visual aspects the simulation ignores.
void collectContent(const String& dir, std::vector<PackedByteArray>& bytes, std::vector<int32_t>& kinds,
                    PropFiles& props)
{
    PackedStringArray names = DirAccess::get_files_at(dir);
    names.sort();
    for (const String& name : names)
    {
        int32_t kind = -1;
        if (name == "scene.json")
            kind = SIM_CONTENT_SCENE;
        else if (name == "prop.json")
            kind = SIM_CONTENT_PROP;
        else if (name == "material.json")
            kind = SIM_CONTENT_MATERIAL;
        if (kind < 0)
            continue;
        bytes.push_back(FileAccess::get_file_as_bytes(dir.path_join(name)));
        kinds.push_back(kind);
        if (kind == SIM_CONTENT_PROP)
        {
            const Variant parsed = JSON::parse_string(bytes.back().get_string_from_utf8());
            if (parsed.get_type() == Variant::DICTIONARY && Dictionary(parsed).has("id"))
                props[String(Dictionary(parsed)["id"]).utf8().get_data()] = parsed;
        }
    }
    PackedStringArray folders = DirAccess::get_directories_at(dir);
    folders.sort();
    for (const String& folder : folders)
        collectContent(dir.path_join(folder), bytes, kinds, props);
}

// Loads the scene `sceneId` from the content/ folder of the checkout. The caller creates the world
// from it, then destroys it with sim_scene_destroy.
SimScene* loadScene(const String& sceneId, String& error, std::map<std::string, SimRoomLight>& lights)
{
    const String dir = ProjectSettings::get_singleton()->globalize_path("res://").path_join("../../content");
    std::vector<PackedByteArray> bytes;
    std::vector<int32_t> kinds;
    PropFiles props;
    collectContent(dir, bytes, kinds, props);
    for (const auto& entry : props)
        readLight(props, entry.first, lights);
    std::vector<SimContentFile> files;
    for (size_t i = 0; i < bytes.size(); ++i)
        files.push_back({kinds[i], reinterpret_cast<const char*>(bytes[i].ptr()), static_cast<size_t>(bytes[i].size())});
    char message[512] = {};
    SimScene* scene = sim_scene_load(files.data(), files.size(), sceneId.utf8().get_data(), message, sizeof message);
    if (!scene)
    {
        error = String("scene '") + sceneId + "' from " + dir + ": " + message;
        return nullptr;
    }
    return scene;
}

Ref<StandardMaterial3D> material(const Color& c, float roughness)
{
    Ref<StandardMaterial3D> mat;
    mat.instantiate();
    mat->set_albedo(c);
    mat->set_roughness(roughness);
    return mat;
}

// A mesh node for one sim object. A character gets a capsule with a visor, so which way it faces
// reads from any angle. A prop with a `light` block gets that light and a small glowing bulb as
// children, so both move with the body; the light is returned in `lightOut`.
Node3D* makeObjectNode(const SimObjectInfo& info, const String& propId, const Vector3& position,
                       const Vector3& roomSize, const SimRoomLight* lightSpec, OmniLight3D** lightOut)
{
    if (info.kind == SIM_OBJECT_ROOM)
    {
        // Walls with openings, floor, ceiling.
        return look::shellPiece(info, position, roomSize);
    }
    auto* root = memnew(Node3D);
    root->set_name(String("Object") + String::num_uint64(info.id));
    if (info.kind == SIM_OBJECT_CURTAIN)
        return root;
    if (!info.is_static)
    {
        const float halfHeight = info.extents[1] + (info.shape == SIM_SHAPE_CAPSULE ? info.extents[0] : 0.0f);
        root->set_meta("air_half_size", Vector3(info.extents[0], halfHeight,
            info.shape == SIM_SHAPE_CAPSULE ? info.extents[0] : info.extents[2]));
    }
    auto* body = memnew(MeshInstance3D);
    if (info.shape == SIM_SHAPE_CYLINDER)
    {
        Ref<CylinderMesh> mesh;
        mesh.instantiate();
        mesh->set_top_radius(info.extents[0]);
        mesh->set_bottom_radius(info.extents[0]);
        mesh->set_height(2.0f * info.extents[1]);
        body->set_mesh(mesh);
    }
    else if (info.shape == SIM_SHAPE_CAPSULE)
    {
        Ref<CapsuleMesh> mesh;
        mesh.instantiate();
        mesh->set_radius(info.extents[0]);
        mesh->set_height(2.0f * (info.extents[0] + info.extents[1]));
        body->set_mesh(mesh);

        Ref<BoxMesh> visorMesh;
        visorMesh.instantiate();
        visorMesh->set_size(Vector3(0.3f, 0.08f, 0.1f));
        auto* visor = memnew(MeshInstance3D);
        visor->set_mesh(visorMesh);
        visor->set_material_override(material(Color(0.1f, 0.1f, 0.12f), 0.2f));
        // Eye height above the capsule centre, on its -Z (forward) face.
        visor->set_position(Vector3(0.0f, SIM_CHARACTER_EYE_HEIGHT - 0.5f * SIM_CHARACTER_HEIGHT,
                                    -info.extents[0] + 0.02f));
        root->add_child(visor);
    }
    else
    {
        Ref<BoxMesh> mesh;
        mesh.instantiate();
        mesh->set_size(Vector3(info.extents[0], info.extents[1], info.extents[2]) * 2.0f);
        body->set_mesh(mesh);
    }
    look::styleMesh(body, info, propId, position.y);
    root->add_child(body);
    if (lightSpec)
    {
        // The light sits inside or under the prop's own mesh; a shadow caster there would put the
        // whole room in shadow.
        body->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        auto* light = memnew(OmniLight3D);
        light->set_name(propId + String("_light"));
        light->set_position(lightSpec->offset);
        light->set_color(lightSpec->colour);
        light->set_param(Light3D::PARAM_ENERGY, lightSpec->energy);
        light->set_param(Light3D::PARAM_RANGE, lightSpec->range);
        light->set_shadow(true);
        root->add_child(light);

        Ref<SphereMesh> bulbMesh;
        bulbMesh.instantiate();
        bulbMesh->set_radius(0.05f);
        bulbMesh->set_height(0.1f);
        Ref<StandardMaterial3D> bulbMaterial;
        bulbMaterial.instantiate();
        bulbMaterial->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
        bulbMaterial->set_albedo(lightSpec->colour);
        bulbMaterial->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
        bulbMaterial->set_emission(lightSpec->colour);
        bulbMaterial->set_emission_energy_multiplier(8.0f);
        auto* bulb = memnew(MeshInstance3D);
        bulb->set_name("Bulb");
        bulb->set_mesh(bulbMesh);
        bulb->set_material_override(bulbMaterial);
        bulb->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        bulb->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
        bulb->set_position(lightSpec->offset);
        root->add_child(bulb);
        if (lightOut)
            *lightOut = light;
    }
    return root;
}
} // namespace

SimRoom::~SimRoom()
{
    shutdown();
}

PackedVector3Array SimRoom::curtain_points(int index, bool skip_sleeping) const
{
    PackedVector3Array points;
    SimCurtain net;
    if (!sim_world_curtain(m_world, index, &net) || (skip_sleeping && !net.awake))
        return points;
    points.resize(SIM_NET_ROWS * SIM_NET_COLS);
    Vector3* dst = points.ptrw();
    for (const auto& p : net.points)
        *dst++ = Vector3(p[0], p[1], p[2]);
    return points;
}

PackedFloat32Array SimRoom::dust_instances(int budget) const
{
    PackedFloat32Array data;
    const int n = std::clamp(budget, 0, sim_particles_read(m_world, nullptr, 0));
    if (n == 0 || data.resize(n * 12) != OK)
        return data;
    // Expand backwards in the same allocation to MultiMesh's three rows per transform.
    float* out = data.ptrw();
    sim_particles_read(m_world, out, n);
    for (int i = n - 1; i >= 0; --i)
    {
        const auto* p = out + i * 4;
        const float rows[]{1, 0, 0, p[0], 0, p[3] ? 0.0f : 1.0f, p[3], p[1] + 0.001f,
                           0, -p[3], p[3] ? 0.0f : 1.0f, p[2]};
        std::copy_n(rows, 12, out + i * 12);
    }
    return data;
}

bool SimRoom::toggle_tank(int actor)
{
    return sim_tank_toggle(m_world, static_cast<SimObjectId>(actor)) != 0;
}

void SimRoom::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("toggle_tank", "actor"), &SimRoom::toggle_tank);
    ClassDB::bind_method(D_METHOD("curtain_points", "index", "skip_sleeping"), &SimRoom::curtain_points);
    ClassDB::bind_method(D_METHOD("dust_instances", "budget"), &SimRoom::dust_instances);
    ClassDB::bind_method(D_METHOD("set_status_label", "path"), &SimRoom::set_status_label);
    ClassDB::bind_method(D_METHOD("get_status_label"), &SimRoom::get_status_label);
    ClassDB::bind_method(D_METHOD("set_scene_id", "id"), &SimRoom::set_scene_id);
    ClassDB::bind_method(D_METHOD("get_scene_id"), &SimRoom::get_scene_id);
    ClassDB::bind_method(D_METHOD("set_gpu_check", "on"), &SimRoom::set_gpu_check);
    ClassDB::bind_method(D_METHOD("get_gpu_check"), &SimRoom::get_gpu_check);
    ClassDB::bind_method(D_METHOD("set_test_steps", "steps"), &SimRoom::set_test_steps);
    ClassDB::bind_method(D_METHOD("get_test_steps"), &SimRoom::get_test_steps);
    ClassDB::bind_method(D_METHOD("shake", "strength", "actor"), &SimRoom::shake, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("add_character", "feet"), &SimRoom::add_character);
    ClassDB::bind_method(D_METHOD("input_character", "id", "move", "yaw", "jump", "sprint"),
                         &SimRoom::input_character);
    ClassDB::bind_method(D_METHOD("character_state", "id"), &SimRoom::character_state);
    ClassDB::bind_method(D_METHOD("raycast", "origin", "displacement", "ignore"), &SimRoom::raycast, DEFVAL(0));
    ClassDB::bind_method(D_METHOD("set_object_visible", "id", "visible"), &SimRoom::set_object_visible);
    ClassDB::bind_method(D_METHOD("set_heat_overlay", "on"), &SimRoom::set_heat_overlay);
    ClassDB::bind_method(D_METHOD("get_heat_overlay"), &SimRoom::get_heat_overlay);
    ClassDB::bind_method(D_METHOD("set_scene_path", "path"), &SimRoom::set_scene_path);
    ClassDB::bind_method(D_METHOD("get_scene_path"), &SimRoom::get_scene_path);
    ClassDB::bind_method(D_METHOD("set_test_causality", "on"), &SimRoom::set_test_causality);
    ClassDB::bind_method(D_METHOD("get_test_causality"), &SimRoom::get_test_causality);
    ClassDB::bind_method(D_METHOD("wipe", "actor"), &SimRoom::wipe);
    ClassDB::bind_method(D_METHOD("toggle_hob", "actor"), &SimRoom::toggle_hob);
    ClassDB::bind_method(D_METHOD("input_hob", "actor", "on"), &SimRoom::input_hob);
    ClassDB::bind_method(D_METHOD("toggle_plug", "actor"), &SimRoom::toggle_plug);
    ClassDB::bind_method(D_METHOD("plug_state"), &SimRoom::plug_state);
    ClassDB::bind_method(D_METHOD("hob_state"), &SimRoom::hob_state);
    ClassDB::bind_method(D_METHOD("floor_film"), &SimRoom::floor_film);
    ClassDB::bind_method(D_METHOD("measure", "key"), &SimRoom::measure);
    ClassDB::bind_method(D_METHOD("prop_transform", "prop"), &SimRoom::prop_transform);
    ClassDB::bind_method(D_METHOD("prop_node", "prop"), &SimRoom::prop_node);
    ClassDB::bind_method(D_METHOD("measurements"), &SimRoom::measurements);
    ClassDB::bind_method(D_METHOD("inspector_text"), &SimRoom::inspector_text);
    ClassDB::bind_method(D_METHOD("toggle_inspector"), &SimRoom::toggle_inspector);
    ClassDB::bind_method(D_METHOD("world_ok"), &SimRoom::world_ok);
    ClassDB::bind_method(D_METHOD("fault_text"), &SimRoom::fault_text);
    ClassDB::bind_method(D_METHOD("scene_error"), &SimRoom::scene_error);
    ClassDB::bind_method(D_METHOD("state_hash"), &SimRoom::state_hash);
    ClassDB::bind_method(D_METHOD("air_velocity", "point"), &SimRoom::air_velocity);
    ClassDB::bind_method(D_METHOD("fan_pose", "index"), &SimRoom::fan_pose);
    ClassDB::bind_method(D_METHOD("air_wake", "index"), &SimRoom::air_wake);
    ClassDB::bind_method(D_METHOD("step_count"), &SimRoom::step_count);

    ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "status_label", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Label"),
                 "set_status_label", "get_status_label");
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "scene_id"), "set_scene_id", "get_scene_id");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "gpu_check"), "set_gpu_check", "get_gpu_check");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "test_steps"), "set_test_steps", "get_test_steps");
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "scene_path", PROPERTY_HINT_FILE, "*.json"), "set_scene_path",
                 "get_scene_path");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "test_causality"), "set_test_causality", "get_test_causality");
}

void SimRoom::_ready()
{
    if (Engine::get_singleton()->is_editor_hint())
        return;

    if (!createWorld())
        return;

    if (m_gpuCheck || m_testSteps > 0)
    {
        m_compute = std::make_unique<RdCompute>();
        String error;
        if (m_compute->init(error))
        {
            const SimComputeHost host = m_compute->host();
            m_gpu = sim_heat_gpu_create(m_world, &host);
            if (!m_gpu)
                error = "sim_heat_gpu_create failed on " + m_compute->deviceName();
        }
        if (m_gpu)
        {
            m_gpuStatus = "GPU = CPU";
            UtilityFunctions::print("SimRoom: GPU backend on ", m_compute->deviceName());
        }
        else
        {
            m_compute.reset();
            m_gpuStatus = "GPU unavailable: " + error;
            UtilityFunctions::print("SimRoom: ", m_gpuStatus);
        }
    }

    if (m_testSteps > 0)
    {
        runTest();
        return;
    }
    if (m_testCausality)
    {
        runCausalityTest();
        return;
    }

    if (!m_statusLabel.is_empty())
        m_label = Object::cast_to<Label>(get_node_or_null(m_statusLabel));
    m_inspectorLayer = memnew(CanvasLayer);
    m_inspectorLayer->set_name("CausalityInspector");
    // A continuous transfer can fill the whole trace before the player requests it with F1.
    m_inspectorLayer->set_visible(false);
    m_inspector = memnew(Label);
    m_inspector->set_anchors_preset(Control::PRESET_TOP_RIGHT);
    m_inspector->set_offset(SIDE_LEFT, -520.0f);
    m_inspector->set_offset(SIDE_RIGHT, -16.0f);
    m_inspector->set_offset(SIDE_TOP, 12.0f);
    m_inspector->add_theme_font_size_override("font_size", 14);
    m_inspectorLayer->add_child(m_inspector);
    add_child(m_inspectorLayer);
    if (loadOverlayRange())
        buildHeatSlice();
    syncObjects();
    updateHeatSlice();
    updateLabel();

    // The steam plume is derived state: it reads the world and draws, and never writes. A run that
    // passes --no-plume has none, which is how the hash comparison checks that.
    if (!OS::get_singleton()->get_cmdline_user_args().has("--no-plume"))
    {
        auto* plume = memnew(SteamPlume);
        plume->set_name("SteamPlume");
        add_child(plume);
        if (!plume->configure(this))
            plume->queue_free();
    }
}

void SimRoom::_exit_tree()
{
    shutdown();
}

// Loads the scene from content/ by id: `-- --scene <id>` on the command line, else the scene_id
// property ("room" by default). A bundle named by scene_path wins over both. If the library
// refuses the scene, no world is made and the reason is logged, so a mistake in the content is
// visible instead of silently running another scene.
bool SimRoom::createWorld()
{
    if (m_scenePath.is_empty())
    {
        String id = m_sceneId;
        const PackedStringArray args = OS::get_singleton()->get_cmdline_user_args();
        for (int64_t i = 0; i + 1 < args.size(); ++i)
            if (args[i] == "--scene")
                id = args[i + 1];
        String error;
        SimScene* scene = loadScene(id, error, m_lightSpecs);
        if (!scene)
            m_sceneError = error;
        else
        {
            SimWorldDesc desc = sim_scene_world_desc(scene);
            m_world = sim_world_create(&desc);
            sim_scene_destroy(scene);
            if (!m_world)
                m_sceneError = "sim_world_create refused the scene '" + id + "'";
        }
    }
    else
    {
        const PackedByteArray bytes = FileAccess::get_file_as_bytes(m_scenePath);
        if (bytes.is_empty())
            m_sceneError = "scene file missing or empty: " + m_scenePath;
        else if (static_cast<size_t>(bytes.size()) > SIM_SCENE_MAX_BYTES)
            m_sceneError = "scene file too large: " + m_scenePath;
        else
        {
            m_world = sim_world_create_scene(reinterpret_cast<const char*>(bytes.ptr()),
                                             static_cast<size_t>(bytes.size()));
            if (!m_world)
                m_sceneError = "sim_world_create_scene refused " + m_scenePath;
        }
    }
    if (!m_world)
    {
        UtilityFunctions::push_error("SimRoom: ", m_sceneError);
        return false;
    }

    const SimHeatParams hp = sim_world_heat_params(m_world);
    m_cellsX = hp.size_x;
    m_cellsZ = hp.size_z;
    m_sliceY = hp.source_index >= 0 ? (hp.source_index / hp.size_x) % hp.size_y : 0;
    // The public API has no cell size. The room object spans the whole grid, so it gives one.
    m_cellSize = 0.25f;
    for (int32_t i = 0; i < sim_world_object_count(m_world); ++i)
    {
        SimObjectInfo info{};
        if (sim_world_object_info(m_world, i, &info) == 1 && info.kind == SIM_OBJECT_ROOM && hp.size_x > 0)
        {
            m_cellSize = 2.0f * info.extents[0] / static_cast<float>(hp.size_x);
            break;
        }
    }
    return true;
}

bool SimRoom::wipe(int64_t actor)
{
    return m_world && sim_world_wipe(m_world, static_cast<SimObjectId>(actor)) == 1;
}

namespace
{
// The index of the hob nearest to `from`, or -1.
int32_t nearestHobIndex(const SimWorld* world, const float from[3])
{
    int32_t best = -1;
    float bestD = 0.0f;
    for (int32_t i = 0; i < sim_world_object_count(world); ++i)
    {
        const char* p = sim_world_object_prop(world, i);
        if (!p || String::utf8(p) != "hob")
            continue;
        float pos[3];
        float rot[4];
        sim_world_object_pose(world, i, pos, rot);
        const float dx = pos[0] - from[0], dy = pos[1] - from[1], dz = pos[2] - from[2];
        const float d = dx * dx + dy * dy + dz * dz;
        if (best < 0 || d < bestD)
        {
            best = i;
            bestD = d;
        }
    }
    return best;
}
} // namespace

bool SimRoom::input_hob(int64_t actor, bool on)
{
    SimCharacterState s{};
    if (!m_world || sim_world_character_state(m_world, static_cast<SimObjectId>(actor), &s) != 1)
        return false;
    const int32_t i = nearestHobIndex(m_world, s.feet);
    SimObjectInfo info{};
    if (i < 0 || sim_world_object_info(m_world, i, &info) != 1)
        return false;
    return sim_world_input_heater(m_world, static_cast<SimObjectId>(actor), info.id, on ? 1 : 0) == 1;
}

bool SimRoom::toggle_hob(int64_t actor)
{
    SimCharacterState s{};
    if (!m_world || sim_world_character_state(m_world, static_cast<SimObjectId>(actor), &s) != 1)
        return false;
    const int32_t i = nearestHobIndex(m_world, s.feet);
    SimObjectInfo info{};
    if (i < 0 || sim_world_object_info(m_world, i, &info) != 1)
        return false;
    const int32_t now = sim_world_heater_state(m_world, info.id);
    return sim_world_input_heater(m_world, static_cast<SimObjectId>(actor), info.id, now == 1 ? 0 : 1) == 1;
}

int SimRoom::hob_state() const
{
    if (!m_world)
        return -1;
    const float origin[3] = {0, 0, 0};
    const int32_t i = nearestHobIndex(m_world, origin);
    SimObjectInfo info{};
    if (i < 0 || sim_world_object_info(m_world, i, &info) != 1)
        return -1;
    return sim_world_heater_state(m_world, info.id);
}

namespace
{
// Index in the object table of `id`, or -1.
int32_t objectIndex(const SimWorld* world, SimObjectId id)
{
    for (int32_t i = 0; i < sim_world_object_count(world); ++i)
    {
        SimObjectInfo info{};
        if (sim_world_object_info(world, i, &info) == 1 && info.id == id)
            return i;
    }
    return -1;
}
} // namespace

bool SimRoom::toggle_plug(int64_t actor)
{
    SimCharacterState s{};
    if (!m_world || sim_world_character_state(m_world, static_cast<SimObjectId>(actor), &s) != 1)
        return false;
    int32_t best = -1;
    float bestD = 0.0f;
    SimCable nearest{};
    for (int32_t c = 0; c < sim_world_cable_count(m_world); ++c)
    {
        SimCable cable{};
        float pos[3]{}, rot[4]{};
        if (sim_world_cable(m_world, c, &cable) != 1 ||
            sim_world_object_pose(m_world, objectIndex(m_world, cable.plug), pos, rot) != 1)
            continue;
        const float dx = pos[0] - s.feet[0], dy = pos[1] - s.feet[1], dz = pos[2] - s.feet[2];
        const float d = dx * dx + dy * dy + dz * dz;
        if (best < 0 || d < bestD)
        {
            best = c;
            bestD = d;
            nearest = cable;
        }
    }
    if (best < 0)
        return false;
    return sim_world_input_plug(m_world, static_cast<SimObjectId>(actor), nearest.plug, nearest.seated || nearest.seating ? 0 : 1) == 1;
}

int SimRoom::plug_state() const
{
    SimCable cable{};
    if (!m_world || sim_world_cable(m_world, 0, &cable) != 1)
        return -1;
    return cable.seating ? 2 : cable.seated;
}

PackedByteArray SimRoom::floor_film() const
{
    PackedByteArray out;
    int64_t cells[SIM_FILM_X * SIM_FILM_Z];
    if (!sim_floor_read(m_world, cells, SIM_FILM_X * SIM_FILM_Z))
        return out;
    out.resize(SIM_FILM_X * SIM_FILM_Z);
    auto* bytes = out.ptrw();
    for (int i = 0; i < SIM_FILM_X * SIM_FILM_Z; ++i)
        bytes[i] = static_cast<uint8_t>(cells[i] > 255 ? 255 : cells[i]);
    return out;
}

int64_t SimRoom::measure(const String& key) const
{
    return m_world ? sim_world_measure(m_world, key.utf8().get_data()) : kUnknown;
}

Vector3 SimRoom::air_velocity(Vector3 point) const
{
    const float at[3]{float(point.x), float(point.y), float(point.z)};
    float v[3]{};
    sim_air_sample(m_world, at, v);
    return Vector3(v[0], v[1], v[2]);
}

Dictionary SimRoom::fan_pose(int index) const
{
    SimFan fan{};
    Dictionary result;
    if (sim_air_fan(m_world, index, &fan))
    {
        result["hub"] = Vector3(fan.hub[0], fan.hub[1], fan.hub[2]);
        result["axis"] = Vector3(fan.direction[0], fan.direction[1], fan.direction[2]);
        result["outlet_m_s"] = fan.outlet_m_s;
        result["rotor_rad_s"] = fan.rotor_rad_s;
    }
    return result;
}

Dictionary SimRoom::air_wake(int index) const
{
    SimWake wake{};
    Dictionary result;
    if (sim_air_wake(m_world, index, &wake))
    {
        result["start"] = Vector3(wake.start[0], wake.start[1], wake.start[2]);
        result["motion"] = Vector3(wake.motion[0], wake.motion[1], wake.motion[2]);
        result["half_size"] = Vector3(wake.half_size[0], wake.half_size[1], wake.half_size[2]);
    }
    return result;
}

Dictionary SimRoom::prop_transform(const String& prop) const
{
    Dictionary d;
    if (!m_world)
        return d;
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        const char* p = sim_world_object_prop(m_world, static_cast<int32_t>(i));
        if (p && String::utf8(p) == prop)
        {
            d["transform"] = m_objects[i]->get_transform();
            return d;
        }
    }
    return d;
}

Node3D* SimRoom::prop_node(const String& prop) const
{
    if (!m_world)
        return nullptr;
    for (size_t i = 0; i < m_objects.size(); ++i)
    {
        const char* p = sim_world_object_prop(m_world, static_cast<int32_t>(i));
        if (p && String::utf8(p) == prop)
            return m_objects[i];
    }
    return nullptr;
}

bool SimRoom::world_ok() const
{
    return m_world && sim_world_ok(m_world) == 1;
}

String SimRoom::fault_text() const
{
    if (!m_world)
        return "no world";
    const char* f = sim_world_fault(m_world);
    return f ? String::utf8(f) : String();
}

Dictionary SimRoom::measurements() const
{
    Dictionary d;
    static const char* const keys[] = {"water_mg", "air_mg", "glass_mg", "towel_mg", "energy_mj",
                                       "evaporated_mg", "condensed_mg", "wiped_mg", "absorbed_mg"};
    if (!m_world)
        return d;
    for (const char* k : keys)
    {
        const int64_t v = sim_world_measure(m_world, k);
        if (v != kUnknown)
            d[String(k)] = v;
    }
    return d;
}

// Records each transfer the last step made, with its reason. Bounded: old lines drop off.
void SimRoom::sampleTrace()
{
    const uint64_t step = sim_world_step_count(m_world);
    if (step == m_lastSampledStep)
        return;
    m_lastSampledStep = step;
    for (const TransferKey& t : kTransfers)
    {
        const int64_t v = sim_world_measure(m_world, t.key);
        if (v == kUnknown || v == 0)
            continue;
        m_trace.push_back("step " + String::num_uint64(step) + ": " + String(t.key).replace("_mg", "") + " " +
                          String::num_int64(v) + " mg, " + String(t.why));
        if (m_trace.size() > kTraceLines)
            m_trace.erase(m_trace.begin());
    }
}

String SimRoom::inspector_text() const
{
    if (!m_world)
        return "no world";
    String text;
    if (!sim_world_ok(m_world))
        text += "FAULT: " + fault_text() + "\nThe world stopped at its last good step.\n\n";
    text += "water " + amount(sim_world_measure(m_world, "water_mg")) + " mg: air " +
            amount(sim_world_measure(m_world, "air_mg")) + ", glass " +
            amount(sim_world_measure(m_world, "glass_mg")) + ", towel " +
            amount(sim_world_measure(m_world, "towel_mg")) + "\nenergy " +
            amount(sim_world_measure(m_world, "energy_mj")) + " mJ\nlast step:";
    for (const TransferKey& t : kTransfers)
        text += String(" ") + String(t.key).replace("_mg", "") + " " + amount(sim_world_measure(m_world, t.key));
    text += "\n";
    for (const String& line : m_trace)
        text += line + String("\n");
    text += "F1 hides this, X wipes with the towel";
    return text;
}

void SimRoom::toggle_inspector()
{
    if (m_inspectorLayer)
        m_inspectorLayer->set_visible(!m_inspectorLayer->is_visible());
}

// Scripted check of the room from the scene file: it loads, the measurements exist, they add up,
// reading them leaves the state hash alone, and a wipe is accepted or refused cleanly.
// Exit 0 on success, 1 on the first failure.
void SimRoom::runCausalityTest()
{
    String failure;
    if (!m_sceneError.is_empty())
        failure = m_sceneError;
    const SimObjectId actor = sim_world_add_character(m_world, std::array<float, 3>{1.0f, 0.05f, 2.4f}.data());
    for (int i = 0; i < 120 && failure.is_empty(); ++i)
    {
        sim_world_step(m_world);
        sampleTrace();
    }
    const int64_t water = sim_world_measure(m_world, "water_mg");
    const int64_t parts = sim_world_measure(m_world, "air_mg") + sim_world_measure(m_world, "glass_mg") +
                          sim_world_measure(m_world, "towel_mg");
    if (failure.is_empty() && (water == kUnknown || water < parts))
        failure = "water_mg " + amount(water) + " is below air + glass + towel " + String::num_int64(parts);
    if (failure.is_empty() && sim_world_measure(m_world, "energy_mj") == kUnknown)
        failure = "energy_mj is unknown";
    for (const TransferKey& t : kTransfers)
        if (failure.is_empty() && sim_world_measure(m_world, t.key) == kUnknown)
            failure = String(t.key) + " is unknown";

    const String hashBefore = state_hash();
    const String text = inspector_text();
    if (failure.is_empty() && hashBefore != state_hash())
        failure = "reading the inspector changed the state hash";
    const bool wipeQueued = wipe(static_cast<int64_t>(actor));
    sim_world_step(m_world);
    sampleTrace();
    if (failure.is_empty() && !world_ok())
        failure = "world faulted: " + fault_text();

    UtilityFunctions::print("causality: ", failure.is_empty() ? "ok" : "FAILED " + failure, ", water ", amount(water),
                            " mg, parts ", parts, ", wipe queued ", wipeQueued, ", wiped last step ",
                            amount(sim_world_measure(m_world, "wiped_mg")), ", absorbed ",
                            amount(sim_world_measure(m_world, "absorbed_mg")), ", ", text.length(), " chars");
    shutdown();
    get_tree()->quit(failure.is_empty() ? 0 : 1);
}

void SimRoom::shutdown()
{
    sim_heat_gpu_destroy(m_gpu);
    m_gpu = nullptr;
    m_compute.reset();
    if (m_world)
    {
        sim_world_destroy(m_world);
        m_world = nullptr;
    }
}

bool SimRoom::shake(double strength, int64_t actor)
{
    return m_world && sim_world_input_shake(m_world, static_cast<SimObjectId>(actor), static_cast<float>(strength)) == 1;
}

int64_t SimRoom::add_character(const Vector3& feet)
{
    if (!m_world)
        return 0;
    const float f[3] = {feet.x, feet.y, feet.z};
    return sim_world_add_character(m_world, f);
}

bool SimRoom::input_grip(int64_t id, const Vector3& aim, int32_t command)
{
    const float direction[3] = {aim.x, aim.y, aim.z};
    return sim_world_input_grip(m_world, static_cast<SimObjectId>(id), direction, command) == 1;
}

bool SimRoom::input_character(int64_t id, const Vector2& move, double yaw, bool jump, bool sprint)
{
    if (!m_world)
        return false;
    SimCharacterInput in{};
    in.move_x = move.x;
    in.move_z = move.y;
    in.yaw = static_cast<float>(yaw);
    in.flags = (jump ? SIM_MOVE_JUMP : 0u) | (sprint ? SIM_MOVE_SPRINT : 0u);
    return sim_world_input_character(m_world, static_cast<SimObjectId>(id), &in) == 1;
}

Dictionary SimRoom::character_state(int64_t id) const
{
    Dictionary d;
    SimCharacterState s{};
    if (!m_world || sim_world_character_state(m_world, static_cast<SimObjectId>(id), &s) != 1)
        return d;
    d["feet"] = Vector3(s.feet[0], s.feet[1], s.feet[2]);
    d["velocity"] = Vector3(s.velocity[0], s.velocity[1], s.velocity[2]);
    d["yaw"] = s.yaw;
    d["grounded"] = s.grounded != 0;
    return d;
}

Dictionary SimRoom::raycast(const Vector3& origin, const Vector3& displacement, int64_t ignore) const
{
    Dictionary d;
    const float o[3] = {origin.x, origin.y, origin.z};
    const float v[3] = {displacement.x, displacement.y, displacement.z};
    SimRayHit hit{};
    if (!m_world || sim_world_raycast(m_world, o, v, static_cast<SimObjectId>(ignore), &hit) != 1)
        return d;
    d["object"] = static_cast<int64_t>(hit.object);
    d["fraction"] = hit.fraction;
    d["position"] = Vector3(hit.position[0], hit.position[1], hit.position[2]);
    d["normal"] = Vector3(hit.normal[0], hit.normal[1], hit.normal[2]);
    return d;
}

void SimRoom::set_heat_overlay(bool on)
{
    if (!m_slice)
        return;
    m_slice->set_visible(on);
    if (on)
        updateHeatSlice(); // it was not redrawn while hidden
}

bool SimRoom::get_heat_overlay() const
{
    return m_slice && m_slice->is_visible();
}

void SimRoom::set_object_visible(int64_t id, bool visible)
{
    syncObjects(); // the object may have been added since the last step
    for (size_t i = 0; i < m_objectIds.size(); ++i)
        if (m_objectIds[i] == static_cast<SimObjectId>(id))
            m_objects[i]->set_visible(visible);
}

String SimRoom::state_hash() const
{
    return m_world ? hex64(sim_world_state_hash(m_world)) : String();
}

int64_t SimRoom::step_count() const
{
    return m_world ? static_cast<int64_t>(sim_world_step_count(m_world)) : 0;
}

void SimRoom::stepOnce()
{
    sim_world_step(m_world);
    if (!m_gpu)
        return;
    if (m_mismatchStep < 0)
    {
        if (!sim_heat_gpu_step(m_gpu) || sim_heat_gpu_matches(m_gpu, m_world) != 1)
        {
            m_mismatchStep = static_cast<int64_t>(sim_world_step_count(m_world));
            m_gpuStatus = "GPU != CPU at step " + String::num_int64(m_mismatchStep);
            UtilityFunctions::push_error("SimRoom: ", m_gpuStatus);
        }
    }
}

void SimRoom::runTest()
{
    int code = 0;
    if (!m_gpu)
    {
        code = 77;
    }
    else
    {
        for (int i = 0; i < m_testSteps; ++i)
        {
            // Shake partway through so the run covers bodies in motion as well as at rest.
            if (i == m_testSteps / 3)
                sim_world_input_shake(m_world, SIM_NO_OBJECT, 4.0f);
            stepOnce();
            if (m_mismatchStep >= 0)
                break;
        }
        code = m_mismatchStep >= 0 ? 1 : 0;
        UtilityFunctions::print("SimRoom test: ", m_testSteps, " steps, ", m_gpuStatus,
                                ", hash ", state_hash(), ", heat total ",
                                String::num_int64(sim_world_heat_total(m_world)));
    }
    shutdown();
    get_tree()->quit(code);
}

void SimRoom::_physics_process(double)
{
    if (!m_world || m_testSteps > 0)
        return;
    stepOnce();
    sampleTrace();
    if (!world_ok() && !m_faultReported)
    {
        m_faultReported = true;
        UtilityFunctions::push_error("SimRoom: world fault: ", fault_text());
    }
    syncObjects();
    if (m_slice && m_slice->is_visible() && sim_world_step_count(m_world) % 4 == 0)
        updateHeatSlice();
    updateLabel();
}

// The temperatures the heat overlay draws as blue and as red come from look/heat_overlay.json
// (units and valid range are in look/README.md). Bad data is refused: the overlay is not built.
bool SimRoom::loadOverlayRange()
{
    const String path = "res://look/heat_overlay.json";
    const Variant parsed = FileAccess::file_exists(path) ? JSON::parse_string(FileAccess::get_file_as_string(path))
                                                         : Variant();
    if (parsed.get_type() != Variant::DICTIONARY)
    {
        UtilityFunctions::push_error("SimRoom: ", path, " is missing or is not a JSON object; no heat overlay");
        return false;
    }
    const Dictionary d = parsed;
    const Variant cold = d.get("cold_c", Variant());
    const Variant hot = d.get("hot_c", Variant());
    const bool numbers = (cold.get_type() == Variant::FLOAT || cold.get_type() == Variant::INT) &&
                         (hot.get_type() == Variant::FLOAT || hot.get_type() == Variant::INT);
    if (!numbers || static_cast<double>(cold) < -100.0 || static_cast<double>(hot) > 1000.0 ||
        !(static_cast<double>(cold) < static_cast<double>(hot)))
    {
        UtilityFunctions::push_error("SimRoom: ", path, ": cold_c and hot_c must be numbers, -100 <= cold_c < hot_c <= 1000");
        return false;
    }
    m_overlayColdC = static_cast<float>(static_cast<double>(cold));
    m_overlayHotC = static_cast<float>(static_cast<double>(hot));
    return true;
}

void SimRoom::buildHeatSlice()
{
    m_heatImage = Image::create_empty(m_cellsX, m_cellsZ, false, Image::FORMAT_RGB8);
    m_heatTexture = ImageTexture::create_from_image(m_heatImage);

    Ref<StandardMaterial3D> mat;
    mat.instantiate();
    mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    mat->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, m_heatTexture);
    mat->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_NEAREST);
    mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
    mat->set_albedo(Color(1, 1, 1, 0.55f));
    mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED);

    const float w = static_cast<float>(m_cellsX) * m_cellSize;
    const float d = static_cast<float>(m_cellsZ) * m_cellSize;
    Ref<PlaneMesh> plane;
    plane.instantiate();
    plane->set_size(Vector2(w, d));

    auto* slice = memnew(MeshInstance3D);
    m_slice = slice;
    slice->set_visible(false); // a debug view: the player turns it on
    slice->set_name("HeatSlice");
    slice->set_mesh(plane);
    slice->set_material_override(mat);
    slice->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
    slice->set_position(Vector3(w * 0.5f, (static_cast<float>(m_sliceY) + 0.5f) * m_cellSize, d * 0.5f));
    add_child(slice);
}

void SimRoom::syncObjects()
{
    if (!m_world)
        return;
    const int32_t n = sim_world_object_count(m_world);
    // The grid spans the room, so its cell counts and cell size give the shell its dimensions.
    const SimHeatParams hp = sim_world_heat_params(m_world);
    const Vector3 roomSize(static_cast<float>(m_cellsX) * m_cellSize, static_cast<float>(hp.size_y) * m_cellSize,
                           static_cast<float>(m_cellsZ) * m_cellSize);
    for (int32_t i = static_cast<int32_t>(m_objects.size()); i < n; ++i)
    {
        SimObjectInfo info{};
        sim_world_object_info(m_world, i, &info);
        float pos[3];
        float rot[4];
        sim_world_object_pose(m_world, i, pos, rot);
        const char* prop = sim_world_object_prop(m_world, i);
        const auto spec = prop ? m_lightSpecs.find(prop) : m_lightSpecs.end();
        OmniLight3D* light = nullptr;
        Node3D* node = makeObjectNode(info, prop ? String::utf8(prop) : String(), Vector3(pos[0], pos[1], pos[2]), roomSize,
                                      spec != m_lightSpecs.end() ? &spec->second : nullptr, &light);
        if (light)
            m_lit.push_back({light, String("temperature_mc:") + String::utf8(prop), spec->second.energy,
                             spec->second.followsTemperature});
        add_child(node);
        m_objects.push_back(node);
        m_objectIds.push_back(info.id);
    }
    for (int32_t i = 0; i < n; ++i)
    {
        float p[3];
        float q[4];
        sim_world_object_pose(m_world, i, p, q);
        Basis basis(Quaternion(q[0], q[1], q[2], q[3]));
        // A character's capsule is symmetric, so the sim keeps its rotation at identity; turn the
        // mesh to the character's facing so the visor shows where it looks.
        SimCharacterState cs{};
        if (sim_world_character_state(m_world, m_objectIds[static_cast<size_t>(i)], &cs) == 1)
            basis = Basis(Vector3(0, 1, 0), cs.yaw);
        m_objects[static_cast<size_t>(i)]->set_transform(Transform3D(basis, Vector3(p[0], p[1], p[2])));
    }
    updateLights();
}

// A light is a child of its object's node, so it already follows the body. A light that follows
// temperature is as bright as its prop is warm: nothing at the air's temperature, full at kLightRiseC
// above it. A prop the simulation reports no temperature for keeps its full energy.
void SimRoom::updateLights()
{
    if (m_lit.empty())
        return;
    constexpr float kLightRiseC = 50.0f;
    const int64_t air = sim_world_measure(m_world, "air_mc");
    for (const LitObject& lit : m_lit)
    {
        if (!lit.followsTemperature)
            continue;
        const int64_t t = sim_world_measure(m_world, lit.temperatureKey.utf8().get_data());
        if (t == INT64_MIN || air == INT64_MIN)
        {
            lit.light->set_param(Light3D::PARAM_ENERGY, lit.energy);
            continue;
        }
        const float rise = static_cast<float>(t - air) / 1000.0f;
        lit.light->set_param(Light3D::PARAM_ENERGY, lit.energy * std::clamp(rise / kLightRiseC, 0.0f, 1.0f));
    }
}

void SimRoom::updateHeatSlice()
{
    if (m_heatImage.is_null())
        return;
    const SimHeatParams hp = sim_world_heat_params(m_world);
    size_t count = 0;
    const int32_t* cells = sim_world_heat_cells(m_world, &count);
    for (int32_t z = 0; z < hp.size_z; ++z)
        for (int32_t x = 0; x < hp.size_x; ++x)
            m_heatImage->set_pixel(x, z, heatColor(cells[(z * hp.size_y + m_sliceY) * hp.size_x + x], m_overlayColdC, m_overlayHotC));
    m_heatTexture->update(m_heatImage);
}

void SimRoom::updateLabel()
{
    if (m_inspector)
        m_inspector->set_text(inspector_text());
    if (!m_label)
        return;
    const SimHeatParams hp = sim_world_heat_params(m_world);
    size_t count = 0;
    const int32_t* cells = sim_world_heat_cells(m_world, &count);
    const float radiatorC = hp.source_index >= 0 && cells
                                ? static_cast<float>(cells[hp.source_index]) / static_cast<float>(SIM_FIXED_ONE)
                                : 0.0f;
    m_label->set_text(
        String("step ") + String::num_uint64(sim_world_step_count(m_world)) +
        "\nstate hash " + state_hash() +
        "\nheat total " + String::num_int64(sim_world_heat_total(m_world)) +
        "\nradiator cell " + String::num(radiatorC, 2) + " C" +
        "\n" + m_gpuStatus +
        (m_sceneError.is_empty() ? String() : "\nBUILT-IN ROOM: " + m_sceneError));
}
