#include "room_look.hpp"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/csg_box3d.hpp>
#include <godot_cpp/classes/csg_shape3d.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/orm_material3d.hpp>
#include <godot_cpp/classes/plane_mesh.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <map>
#include <string>

using namespace godot;

namespace
{
// ---- Reading the look files -------------------------------------------------------------------

Dictionary readJson(const String& path)
{
    if (!FileAccess::file_exists(path))
    {
        UtilityFunctions::push_warning("room look: missing ", path);
        return Dictionary();
    }
    const Variant parsed = JSON::parse_string(FileAccess::get_file_as_string(path));
    if (parsed.get_type() != Variant::DICTIONARY)
    {
        UtilityFunctions::push_warning("room look: ", path, " is not a JSON object");
        return Dictionary();
    }
    return parsed;
}

// Loaded on first use and dropped by look::releaseCaches() before the engine shuts down; a
// texture held in a static would otherwise outlive the rendering server.
// These are heap objects made after the extension has initialised: a Godot type constructed as a
// global would run before godot-cpp is ready and fail the library load.
struct Cache
{
    Dictionary objectLooks;
    Dictionary shellLook;
    std::map<std::string, Ref<Material>> materials;
    std::map<std::string, String> propMaterials; // prop id -> material id from its prop.json
};
Cache* g_cache = nullptr;

Cache& cache()
{
    if (!g_cache)
    {
        g_cache = new Cache();
        g_cache->objectLooks = readJson("res://look/object_looks.json");
        g_cache->shellLook = readJson("res://look/room_shell.json");
    }
    return *g_cache;
}

const Dictionary& objectLooks()
{
    return cache().objectLooks;
}

const Dictionary& shellLook()
{
    return cache().shellLook;
}

double number(const Dictionary& d, const char* key, double fallback)
{
    return d.has(key) ? static_cast<double>(d[key]) : fallback;
}

Color colour(const Dictionary& d, const char* key, const Color& fallback)
{
    if (!d.has(key))
        return fallback;
    const Array a = d[key];
    if (a.size() < 3)
        return fallback;
    return Color(static_cast<float>(static_cast<double>(a[0])), static_cast<float>(static_cast<double>(a[1])),
                 static_cast<float>(static_cast<double>(a[2])),
                 a.size() > 3 ? static_cast<float>(static_cast<double>(a[3])) : 1.0f);
}

Dictionary section(const Dictionary& d, const char* key)
{
    return d.has(key) ? Dictionary(d[key]) : Dictionary();
}

// ---- Materials --------------------------------------------------------------------------------

String materialsRoot()
{
    const String rel = String(objectLooks().get("materials_root", "../../content/materials"));
    return ProjectSettings::get_singleton()->globalize_path("res://").path_join(rel).simplify_path();
}

Ref<ImageTexture> loadTexture(const String& path)
{
    Ref<Image> image = Image::load_from_file(path);
    if (image.is_null() || image->is_empty())
    {
        UtilityFunctions::push_warning("room look: cannot read texture ", path);
        return Ref<ImageTexture>();
    }
    image->generate_mipmaps();
    return ImageTexture::create_from_image(image);
}

Ref<Material> flatMaterial(const Color& tint, float roughness)
{
    Ref<StandardMaterial3D> mat;
    mat.instantiate();
    mat->set_albedo(tint);
    mat->set_roughness(roughness);
    return mat;
}

// A material from content/materials/<id>/material.json, cached per id and tile scale. Empty
// reference if the folder is missing or malformed, so a missing texture is logged but does not
// stop the room from loading.
Ref<Material> contentMaterial(const String& id, float tileScale)
{
    const std::string key = (id + String("@") + String::num(tileScale, 3)).utf8().get_data();
    auto& materials = cache().materials;
    const auto found = materials.find(key);
    if (found != materials.end())
        return found->second;

    Ref<Material> result;
    const String folder = materialsRoot().path_join(id);
    const String jsonPath = folder.path_join("material.json");
    if (FileAccess::file_exists(jsonPath))
    {
        const Variant parsed = JSON::parse_string(FileAccess::get_file_as_string(jsonPath));
        if (parsed.get_type() == Variant::DICTIONARY)
        {
            const Dictionary visual = section(parsed, "visual");
            const float tile = static_cast<float>(number(visual, "tile_metres", 1.0)) / tileScale;

            Ref<ORMMaterial3D> mat;
            mat.instantiate();
            mat->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
            // Object-space triplanar projection: the texture keeps its real-world size on any box
            // without UVs, and a rigid body carries it along as it moves.
            mat->set_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR, true);
            mat->set_uv1_triplanar_blend_sharpness(8.0f);
            mat->set_uv1_scale(Vector3(1.0f, 1.0f, 1.0f) / tile);
            if (visual.has("albedo"))
                mat->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, loadTexture(folder.path_join(String(visual["albedo"]))));
            if (visual.has("normal"))
            {
                mat->set_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING, true);
                mat->set_texture(BaseMaterial3D::TEXTURE_NORMAL, loadTexture(folder.path_join(String(visual["normal"]))));
            }
            if (visual.has("arm"))
                mat->set_texture(BaseMaterial3D::TEXTURE_ORM, loadTexture(folder.path_join(String(visual["arm"]))));
            result = mat;
        }
    }
    if (result.is_null())
        UtilityFunctions::push_warning("room look: no usable material '", id, "' in ", folder);
    materials[key] = result;
    return result;
}

// A look entry ({material, tile, tint, roughness}) turned into a material.
Ref<Material> materialFor(const Dictionary& entry)
{
    const Color tint = colour(entry, "tint", Color(1, 1, 1));
    const float roughness = static_cast<float>(number(entry, "roughness", 0.9));
    Ref<Material> mat;
    if (entry.has("material"))
        mat = contentMaterial(String(entry["material"]), static_cast<float>(number(entry, "tile", 1.0)));
    if (mat.is_null())
        return flatMaterial(tint, roughness);
    if (tint != Color(1, 1, 1))
    {
        // A tint needs its own copy: share the textures, not the colour.
        Ref<Resource> dup = mat->duplicate();
        Ref<BaseMaterial3D> copy;
        copy = dup;
        copy->set_albedo(tint);
        return copy;
    }
    return mat;
}

// The material a prop is made of, from content/props/<id>/prop.json (the same file the simulation
// loaded it from). Empty if the prop has no file.
String propMaterial(const String& propId)
{
    const std::string key = propId.utf8().get_data();
    auto& cached = cache().propMaterials;
    const auto found = cached.find(key);
    if (found != cached.end())
        return found->second;
    // The prop's own material, or the nearest one along its `extends` chain, as the simulation
    // resolves it. The depth cap only keeps a bad file from hanging the host; the simulation has
    // already refused cycles.
    String id;
    const String root = ProjectSettings::get_singleton()
                            ->globalize_path("res://")
                            .path_join(String(objectLooks().get("props_root", "../../content/props")))
                            .simplify_path();
    String at = propId;
    for (int depth = 0; depth < 64 && id.is_empty() && !at.is_empty(); ++depth)
    {
        const String path = root.path_join(at).path_join("prop.json");
        if (!FileAccess::file_exists(path))
            break;
        const Variant parsed = JSON::parse_string(FileAccess::get_file_as_string(path));
        if (parsed.get_type() != Variant::DICTIONARY)
            break;
        const Dictionary prop = parsed;
        id = String(prop.get("material", ""));
        at = String(prop.get("extends", ""));
    }
    cached[key] = id;
    return id;
}

// ---- Shell openings ---------------------------------------------------------------------------

MeshInstance3D* box(const Vector3& size, const Vector3& centre, const Ref<Material>& mat, bool castShadow = true)
{
    Ref<BoxMesh> mesh;
    mesh.instantiate();
    mesh->set_size(size);
    auto* node = memnew(MeshInstance3D);
    node->set_mesh(mesh);
    node->set_position(centre);
    node->set_material_override(mat);
    if (!castShadow)
        node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
    return node;
}

// An opening in a wall's own frame (origin at the wall's centre).
struct Opening
{
    bool alongX = true; // the wall's normal is X, so the opening spans Z
    Vector3 centre;
    Vector3 size; // the thickness axis is the cutter's depth
    Dictionary data;
};

// A liner just inside the opening's edge, reaching slightly proud of both wall faces.
void addTrim(Node3D* root, const Opening& o, float thickness, float frame, bool sill, const Ref<Material>& mat)
{
    const float depth = thickness + 0.03f;
    const float w = o.alongX ? o.size.z : o.size.x;
    const float h = o.size.y;
    auto place = [&](float across, float up, float acrossSize, float upSize) {
        const Vector3 size = o.alongX ? Vector3(depth, upSize, acrossSize) : Vector3(acrossSize, upSize, depth);
        const Vector3 at = o.alongX ? Vector3(0.0f, o.centre.y + up, o.centre.z + across)
                                    : Vector3(o.centre.x + across, o.centre.y + up, 0.0f);
        root->add_child(box(size, at, mat));
    };
    place(-(w * 0.5f - frame * 0.5f), 0.0f, frame, h);
    place(+(w * 0.5f - frame * 0.5f), 0.0f, frame, h);
    place(0.0f, h * 0.5f - frame * 0.5f, w, frame); // head
    if (sill)
        place(0.0f, -(h * 0.5f - frame * 0.5f), w, frame);
}

// Windows are cut in a wall whose normal is X.
void addWindow(Node3D* root, const Opening& o, float thickness, float frame, const Ref<Material>& trim,
               const Dictionary& glassLook)
{
    addTrim(root, o, thickness, frame, true, trim);

    Ref<StandardMaterial3D> glass;
    glass.instantiate();
    glass->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
    glass->set_albedo(colour(glassLook, "colour", Color(0.85f, 0.93f, 1.0f, 0.06f)));
    glass->set_roughness(static_cast<float>(number(glassLook, "roughness", 0.04)));
    glass->set_specular(0.9f);
    root->add_child(box(Vector3(0.006f, o.size.y, o.size.z), o.centre, glass, false));

    // Half-drawn wooden blinds break the sun into bands. The same slats shadow the floor and fog.
    const double count = number(o.data, "blind_slats", 0);
    if (count >= 1 && count <= 16 && count == static_cast<int>(count))
    {
        const float pitch = o.size.y * 0.5f / static_cast<float>(count);
        for (float side : {-0.4f, 0.4f})
        {
            const float x = -thickness - pitch * 0.4f;
            root->add_child(box(Vector3(0.008f, o.size.y * 0.5f, 0.008f),
                                o.centre + Vector3(x, o.size.y * 0.25f, side * o.size.z), trim));
        }
        root->add_child(box(Vector3(thickness * 1.5f, frame, o.size.z + frame * 2),
                            o.centre + Vector3(-thickness, o.size.y * 0.5f, 0), trim));
        for (int i = 0; i < static_cast<int>(count); ++i)
        {
            const float y = o.size.y * 0.5f - (static_cast<float>(i) + 0.5f) * pitch;
            auto* slat = box(Vector3(pitch * 0.78f, pitch * 0.09f, o.size.z),
                             o.centre + Vector3(-thickness - pitch * 0.4f, y, 0), trim);
            slat->rotate_z(-0.32f);
            root->add_child(slat);
        }
    }

    const float bar = static_cast<float>(number(o.data, "mullion_width", 0.04));
    if (bar > 0.0f)
    {
        root->add_child(box(Vector3(0.05f, o.size.y, bar), o.centre, trim));
        const float crossAt = static_cast<float>(number(o.data, "crossbar_height", o.size.y * 0.5));
        root->add_child(box(Vector3(0.05f, bar, o.size.z),
                            Vector3(o.centre.x, o.centre.y - o.size.y * 0.5f + crossAt, o.centre.z), trim));
    }
}

// Doors are cut in a wall whose normal is Z. The leaf hangs on the outside face and swings toward +Z.
// The simulation's collision does not open, so the data keeps the leaf closed (angle 0) until the
// scene data says a door is open; a swung leaf is drawn outside the room, never where a character
// could walk.
void addDoor(Node3D* root, const Opening& o, float thickness, float frame, const Ref<Material>& trim)
{
    addTrim(root, o, thickness, frame, false, trim);

    Dictionary leafLook;
    leafLook["material"] = o.data.get("leaf_material", "");
    leafLook["tile"] = o.data.get("leaf_tile", 1.0);
    const float leafThickness = static_cast<float>(number(o.data, "leaf_thickness", 0.045));
    const float angle = static_cast<float>(number(o.data, "leaf_angle_deg", 0.0));

    auto* hinge = memnew(Node3D);
    hinge->set_position(Vector3(o.centre.x - o.size.x * 0.5f, o.centre.y, thickness * 0.5f + 0.03f));
    hinge->set_rotation_degrees(Vector3(0.0f, angle, 0.0f));
    hinge->add_child(box(Vector3(o.size.x - 0.02f, o.size.y - 0.02f, leafThickness),
                         Vector3((o.size.x - 0.02f) * 0.5f, 0.0f, 0.0f), materialFor(leafLook)));
    root->add_child(hinge);
}
} // namespace

namespace look
{
void releaseCaches()
{
    delete g_cache;
    g_cache = nullptr;
}

void styleMesh(GeometryInstance3D* mesh, const SimObjectInfo& info, const String& propId)
{
    // A prop is looked up by its id; a character has no prop and uses the "character" entry.
    const Dictionary props = section(objectLooks(), "props");
    const String key = info.kind == SIM_OBJECT_CHARACTER ? String("character") : propId;
    Dictionary entry = props.has(key) ? Dictionary(props[key]).duplicate() : section(objectLooks(), "fallback").duplicate();
    if (!propId.is_empty())
        entry["material"] = propMaterial(propId);
    mesh->set_material_override(materialFor(entry));
    if (!info.is_static)
        mesh->set_gi_mode(GeometryInstance3D::GI_MODE_DISABLED);
}

Node3D* shellPiece(const SimObjectInfo& info, const Vector3& position, const Vector3& roomSize)
{
    auto* root = memnew(Node3D);
    root->set_name(String("Object") + String::num_uint64(info.id));
    const Vector3 ext(info.extents[0], info.extents[1], info.extents[2]);
    const Dictionary shell = shellLook();

    // Thin along Y: floor (below the room's middle) or ceiling. Thin along X or Z: a wall.
    if (ext.y < ext.x && ext.y < ext.z)
    {
        const bool isFloor = position.y < roomSize.y * 0.5f;
        root->add_child(box(ext * 2.0f, Vector3(), materialFor(section(shell, isFloor ? "floor" : "ceiling"))));
        if (isFloor)
        {
            // The ground outside, level with the floor's underside, so the window and the open
            // door show something under the sky.
            const Dictionary ground = section(shell, "ground");
            const float size = static_cast<float>(number(ground, "size", 120.0));
            Ref<PlaneMesh> plane;
            plane.instantiate();
            plane->set_size(Vector2(size, size));
            auto* node = memnew(MeshInstance3D);
            node->set_name("Ground");
            node->set_mesh(plane);
            node->set_material_override(materialFor(ground));
            node->set_position(Vector3(0.0f, -ext.y, 0.0f));
            root->add_child(node);
        }
        return root;
    }

    const bool thinX = ext.x < ext.z;
    const bool plusSide = thinX ? position.x > roomSize.x * 0.5f : position.z > roomSize.z * 0.5f;
    const char* wallName = thinX ? (plusSide ? "+x" : "-x") : (plusSide ? "+z" : "-z");
    const float thickness = (thinX ? ext.x : ext.z) * 2.0f;
    const float frame = static_cast<float>(number(shell, "frame_width", 0.06));
    const Ref<Material> trim = materialFor(section(shell, "trim"));

    auto* wall = memnew(CSGBox3D);
    wall->set_size(ext * 2.0f);
    wall->set_material(materialFor(section(shell, "wall")));
    root->add_child(wall);

    const Array openings = shell.has("openings") ? Array(shell["openings"]) : Array();
    for (int64_t i = 0; i < openings.size(); ++i)
    {
        const Dictionary d = openings[i];
        if (String(d.get("wall", "")) != wallName)
            continue;
        const float width = static_cast<float>(number(d, "width", 1.0));
        const float height = static_cast<float>(number(d, "height", 1.0));
        const float sill = static_cast<float>(number(d, "sill", 0.0));
        const float along = static_cast<float>(number(d, "centre", 0.0));

        Opening o;
        o.alongX = thinX;
        o.data = d;
        const float centreY = sill + height * 0.5f - position.y;
        // The cutter is a little thicker than the wall so no sliver of face is left coplanar.
        const float cut = thickness + 0.2f;
        if (thinX)
        {
            o.centre = Vector3(0.0f, centreY, along - position.z);
            o.size = Vector3(cut, height, width);
        }
        else
        {
            o.centre = Vector3(along - position.x, centreY, 0.0f);
            o.size = Vector3(width, height, cut);
        }

        auto* subtract = memnew(CSGBox3D);
        subtract->set_operation(CSGShape3D::OPERATION_SUBTRACTION);
        subtract->set_size(o.size);
        subtract->set_position(o.centre);
        wall->add_child(subtract);

        if (String(d.get("type", "")) == "door")
            addDoor(root, o, thickness, frame, trim);
        else
            addWindow(root, o, thickness, frame, trim, section(shell, "glass"));
    }
    return root;
}
} // namespace look
