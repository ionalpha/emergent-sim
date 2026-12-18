#include "sim_room.hpp"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/capsule_mesh.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/plane_mesh.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace
{
constexpr float kSliceMinC = 16.0f; // ambient: blue
constexpr float kSliceMaxC = 40.0f; // red and above

Color kindColor(int32_t kind)
{
    switch (kind)
    {
    case SIM_OBJECT_ROOM: return Color(0.62f, 0.60f, 0.56f);
    case SIM_OBJECT_RADIATOR: return Color(0.85f, 0.85f, 0.88f);
    case SIM_OBJECT_TOWEL: return Color(0.20f, 0.45f, 0.75f);
    case SIM_OBJECT_PHOTOGRAPH: return Color(0.95f, 0.92f, 0.80f);
    case SIM_OBJECT_CHARACTER: return Color(0.85f, 0.55f, 0.25f);
    default: return Color(0.55f, 0.38f, 0.22f);
    }
}

Color heatColor(int32_t cell)
{
    const float c = static_cast<float>(cell) / static_cast<float>(SIM_FIXED_ONE);
    const float t = std::clamp((c - kSliceMinC) / (kSliceMaxC - kSliceMinC), 0.0f, 1.0f);
    return Color(0.15f, 0.25f, 0.9f).lerp(Color(1.0f, 0.15f, 0.05f), t);
}

String hex64(uint64_t v)
{
    return String::num_uint64(v, 16).lpad(16, "0");
}

// Every scene.json, prop.json and material.json under `dir`, read into `files` (path order).
// The simulation never opens a file; this host reads them and hands over the bytes.
void collectContent(const String& dir, std::vector<PackedByteArray>& bytes, std::vector<int32_t>& kinds)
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
    }
    PackedStringArray folders = DirAccess::get_directories_at(dir);
    folders.sort();
    for (const String& folder : folders)
        collectContent(dir.path_join(folder), bytes, kinds);
}

// Loads the scene `sceneId` from the content/ folder of the checkout. The caller creates the world
// from it, then destroys it with sim_scene_destroy.
SimScene* loadScene(const String& sceneId, String& error)
{
    const String dir = ProjectSettings::get_singleton()->globalize_path("res://").path_join("../../content");
    std::vector<PackedByteArray> bytes;
    std::vector<int32_t> kinds;
    collectContent(dir, bytes, kinds);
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
// reads from any angle.
Node3D* makeObjectNode(const SimObjectInfo& info)
{
    auto* root = memnew(Node3D);
    root->set_name(String("Object") + String::num_uint64(info.id));
    auto* body = memnew(MeshInstance3D);
    if (info.shape == SIM_SHAPE_CAPSULE)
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
    body->set_material_override(material(kindColor(info.kind), info.kind == SIM_OBJECT_RADIATOR ? 0.35f : 0.9f));
    root->add_child(body);
    return root;
}
} // namespace

SimRoom::~SimRoom()
{
    shutdown();
}

void SimRoom::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("set_status_label", "path"), &SimRoom::set_status_label);
    ClassDB::bind_method(D_METHOD("get_status_label"), &SimRoom::get_status_label);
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
    ClassDB::bind_method(D_METHOD("state_hash"), &SimRoom::state_hash);
    ClassDB::bind_method(D_METHOD("step_count"), &SimRoom::step_count);

    ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "status_label", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Label"),
                 "set_status_label", "get_status_label");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "gpu_check"), "set_gpu_check", "get_gpu_check");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "test_steps"), "set_test_steps", "get_test_steps");
}

void SimRoom::_ready()
{
    if (Engine::get_singleton()->is_editor_hint())
        return;

    String sceneError;
    SimScene* scene = loadScene("room", sceneError);
    if (!scene)
    {
        UtilityFunctions::push_error("SimRoom: ", sceneError);
        return;
    }
    m_desc = sim_scene_world_desc(scene);
    m_world = sim_world_create(&m_desc);
    sim_scene_destroy(scene);
    m_desc.scene = nullptr;
    if (!m_world)
    {
        UtilityFunctions::push_error("SimRoom: sim_world_create failed");
        return;
    }
    const SimWorldDesc& desc = m_desc;
    m_sliceY = std::max(0, desc.source_y);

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

    if (!m_statusLabel.is_empty())
        m_label = Object::cast_to<Label>(get_node_or_null(m_statusLabel));
    buildHeatSlice();
    syncObjects();
    updateHeatSlice();
    updateLabel();
}

void SimRoom::_exit_tree()
{
    shutdown();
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
    syncObjects();
    if (sim_world_step_count(m_world) % 4 == 0)
        updateHeatSlice();
    updateLabel();
}

void SimRoom::buildHeatSlice()
{
    const SimWorldDesc& desc = m_desc;
    m_heatImage = Image::create_empty(desc.cells_x, desc.cells_z, false, Image::FORMAT_RGB8);
    m_heatTexture = ImageTexture::create_from_image(m_heatImage);

    Ref<StandardMaterial3D> mat;
    mat.instantiate();
    mat->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    mat->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, m_heatTexture);
    mat->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_NEAREST);
    mat->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
    mat->set_albedo(Color(1, 1, 1, 0.55f));
    mat->set_cull_mode(BaseMaterial3D::CULL_DISABLED);

    const float w = static_cast<float>(desc.cells_x) * desc.cell_size;
    const float d = static_cast<float>(desc.cells_z) * desc.cell_size;
    Ref<PlaneMesh> plane;
    plane.instantiate();
    plane->set_size(Vector2(w, d));

    auto* slice = memnew(MeshInstance3D);
    slice->set_name("HeatSlice");
    slice->set_mesh(plane);
    slice->set_material_override(mat);
    slice->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
    slice->set_position(Vector3(w * 0.5f, (static_cast<float>(m_sliceY) + 0.5f) * desc.cell_size, d * 0.5f));
    add_child(slice);
}

void SimRoom::syncObjects()
{
    if (!m_world)
        return;
    const int32_t n = sim_world_object_count(m_world);
    for (int32_t i = static_cast<int32_t>(m_objects.size()); i < n; ++i)
    {
        SimObjectInfo info{};
        sim_world_object_info(m_world, i, &info);
        Node3D* node = makeObjectNode(info);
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
            m_heatImage->set_pixel(x, z, heatColor(cells[(z * hp.size_y + m_sliceY) * hp.size_x + x]));
    m_heatTexture->update(m_heatImage);
}

void SimRoom::updateLabel()
{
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
        "\n" + m_gpuStatus);
}
