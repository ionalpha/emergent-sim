#include "steam_plume.hpp"

#include "sim_room.hpp"

#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/curve.hpp>
#include <godot_cpp/classes/cylinder_mesh.hpp>
#include <godot_cpp/classes/curve_texture.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/gradient.hpp>
#include <godot_cpp/classes/gradient_texture1_d.hpp>
#include <godot_cpp/classes/gradient_texture2d.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/torus_mesh.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <climits>
#include <cmath>

using namespace godot;

namespace
{
constexpr int64_t kUnknown = INT64_MIN;

// A reader that refuses what is out of range and says which field.
struct Reader
{
    Dictionary root;
    String error;

    Dictionary section(const char* name)
    {
        if (!root.has(name) || root[name].get_type() != Variant::DICTIONARY)
        {
            fail(String(name) + ": missing section");
            return Dictionary();
        }
        return root[name];
    }
    void fail(const String& what)
    {
        if (error.is_empty())
            error = what;
    }
    void number(const Dictionary& d, const char* sect, const char* key, double lo, double hi, double& out)
    {
        if (!d.has(key) || (d[key].get_type() != Variant::FLOAT && d[key].get_type() != Variant::INT))
        {
            fail(String(sect) + "." + key + ": missing or not a number");
            return;
        }
        const double v = d[key];
        if (!(v >= lo && v <= hi))
        {
            fail(String(sect) + "." + key + ": " + String::num(v) + " is outside " + String::num(lo) + " to " +
                 String::num(hi));
            return;
        }
        out = v;
    }
    void whole(const Dictionary& d, const char* sect, const char* key, int lo, int hi, int& out)
    {
        double v = out;
        number(d, sect, key, lo, hi, v);
        out = static_cast<int>(v);
    }
    void colour(const Dictionary& d, const char* sect, const char* key, Color& out)
    {
        if (!d.has(key) || d[key].get_type() != Variant::ARRAY || Array(d[key]).size() < 3)
        {
            fail(String(sect) + "." + key + ": expected [r, g, b] or [r, g, b, a]");
            return;
        }
        const Array a = d[key];
        float c[4] = {0, 0, 0, 1};
        for (int i = 0; i < std::min<int>(4, static_cast<int>(a.size())); ++i)
        {
            const double v = a[i];
            if (!(v >= 0.0 && v <= 1.0))
            {
                fail(String(sect) + "." + key + ": components are 0 to 1");
                return;
            }
            c[i] = static_cast<float>(v);
        }
        out = Color(c[0], c[1], c[2], c[3]);
    }
};

// The aspect block `name` of a parsed prop.json (under "aspects"), or an empty dictionary.
Dictionary aspectOf(const Variant& prop, const char* name)
{
    if (prop.get_type() != Variant::DICTIONARY)
        return Dictionary();
    const Variant aspects = Dictionary(prop).get("aspects", Variant());
    if (aspects.get_type() != Variant::DICTIONARY)
        return Dictionary();
    const Variant block = Dictionary(aspects).get(name, Variant());
    return block.get_type() == Variant::DICTIONARY ? Dictionary(block) : Dictionary();
}

Vector3 bodyHalf(const Variant& prop)
{
    const Array col = aspectOf(prop, "body").get("collision", Array());
    if (col.is_empty() || col[0].get_type() != Variant::DICTIONARY)
        return Vector3(0.1f, 0.0075f, 0.1f);
    const Dictionary shape = col[0];
    if (shape.has("cylinder"))
    {
        const Dictionary cylinder = shape["cylinder"];
        const float radius = cylinder["radius"];
        return Vector3(radius, cylinder["half_height"], radius);
    }
    const Dictionary box = shape.get("box", Dictionary());
    const Array half = box.get("half", Array());
    if (half.size() != 3)
        return Vector3(0.1f, 0.0075f, 0.1f);
    return Vector3(half[0], half[1], half[2]);
}

MeshInstance3D* boxPiece(Node3D* parent, const Vector3& size, const Vector3& at, const Ref<Material>& material)
{
    Ref<BoxMesh> mesh;
    mesh.instantiate();
    mesh->set_size(size);
    MeshInstance3D* mi = memnew(MeshInstance3D);
    mi->set_mesh(mesh);
    mi->set_material_override(material);
    mi->set_position(at);
    parent->add_child(mi);
    return mi;
}

MeshInstance3D* roundPiece(Node3D* parent, float radius, float height, float y,
                           const Ref<Material>& finish, bool open = false, bool inward = false)
{
    Ref<CylinderMesh> mesh;
    mesh.instantiate();
    mesh->set_top_radius(radius);
    mesh->set_bottom_radius(radius);
    mesh->set_height(height);
    mesh->set_rings(0);
    mesh->set_cap_top(!open);
    mesh->set_cap_bottom(!open);
    mesh->set_flip_faces(inward);
    auto* piece = memnew(MeshInstance3D);
    piece->set_mesh(mesh);
    piece->set_material_override(finish);
    piece->set_position(Vector3(0, y, 0));
    parent->add_child(piece);
    return piece;
}

double smooth01(double v, double lo, double hi)
{
    const double t = std::clamp((v - lo) / (hi - lo), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// A soft round puff: opaque centre fading to nothing at the rim, so overlapped quads read as one cloud.
Ref<GradientTexture2D> puffTexture()
{
    Ref<Gradient> g;
    g.instantiate();
    PackedFloat32Array offsets;
    offsets.push_back(0.0f);
    offsets.push_back(0.45f);
    offsets.push_back(1.0f);
    PackedColorArray colours;
    colours.push_back(Color(1, 1, 1, 1));
    colours.push_back(Color(1, 1, 1, 0.35f));
    colours.push_back(Color(1, 1, 1, 0));
    g->set_offsets(offsets);
    g->set_colors(colours);
    Ref<GradientTexture2D> t;
    t.instantiate();
    t->set_gradient(g);
    t->set_fill(GradientTexture2D::FILL_RADIAL);
    t->set_fill_from(Vector2(0.5f, 0.5f));
    t->set_fill_to(Vector2(1.0f, 0.5f));
    t->set_width(64);
    t->set_height(64);
    return t;
}

Ref<StandardMaterial3D> billboardMaterial(const Ref<Texture2D>& tex)
{
    Ref<StandardMaterial3D> m;
    m.instantiate();
    m->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    m->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
    m->set_blend_mode(BaseMaterial3D::BLEND_MODE_MIX);
    m->set_billboard_mode(BaseMaterial3D::BILLBOARD_PARTICLES);
    m->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    // Without this, billboarding drops the particle's scale and every puff is the quad's full 1 m.
    m->set_flag(BaseMaterial3D::FLAG_BILLBOARD_KEEP_SCALE, true);
    m->set_particles_anim_h_frames(1);
    m->set_particles_anim_v_frames(1);
    m->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, tex);
    m->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    m->set_flag(BaseMaterial3D::FLAG_DISABLE_FOG, false);
    return m;
}
} // namespace

void SteamPlume::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("get_intensity"), &SteamPlume::get_intensity);
    ClassDB::bind_method(D_METHOD("get_humidity"), &SteamPlume::get_humidity);
    ClassDB::bind_method(D_METHOD("get_uses_fog_volume"), &SteamPlume::get_uses_fog_volume);
}

bool SteamPlume::load(Look& look)
{
    const String path = "res://look/steam.json";
    if (!FileAccess::file_exists(path))
    {
        UtilityFunctions::push_warning("steam: missing ", path, "; no plume");
        return false;
    }
    const Variant parsed = JSON::parse_string(FileAccess::get_file_as_string(path));
    if (parsed.get_type() != Variant::DICTIONARY)
    {
        UtilityFunctions::push_error("steam: ", path, " is not a JSON object; no plume");
        return false;
    }
    Reader r;
    r.root = parsed;

    if (!r.root.has("vessel_props") || r.root["vessel_props"].get_type() != Variant::ARRAY ||
        Array(r.root["vessel_props"]).is_empty())
        r.fail("vessel_props: expected a list of prop ids");
    else
        m_propId = String(Array(r.root["vessel_props"])[0]).utf8().get_data();

    const Dictionary in = r.section("intensity");
    r.number(in, "intensity", "full_rate_mg_per_step", 0.01, 100000, look.fullRate);
    r.number(in, "intensity", "smoothing_steps", 1, 3600, look.smoothing);
    r.number(in, "intensity", "warm_start_c", 0, 99, look.warmStartC);
    r.number(in, "intensity", "warm_max_intensity", 0, 1, look.warmMax);

    const Dictionary hu = r.section("humidity");
    r.number(hu, "humidity", "persist_start_permille", 0, 999, look.persistStart);
    r.number(hu, "humidity", "persist_full_permille", 1, 1000, look.persistFull);
    r.number(hu, "humidity", "lifetime_dry_s", 0.05, 60, look.lifeDry);
    r.number(hu, "humidity", "lifetime_saturated_s", 0.05, 60, look.lifeSat);
    r.number(hu, "humidity", "spread_dry", 0.05, 10, look.spreadDry);
    r.number(hu, "humidity", "spread_saturated", 0.05, 10, look.spreadSat);
    r.number(hu, "humidity", "alpha_dry", 0, 1, look.alphaDry);
    r.number(hu, "humidity", "alpha_saturated", 0, 1, look.alphaSat);
    if (look.persistStart >= look.persistFull)
        r.fail("humidity.persist_start_permille must be below persist_full_permille");

    const Dictionary pl = r.section("plume");
    r.whole(pl, "plume", "particles_max", 1, 4096, look.particles);
    r.number(pl, "plume", "emit_radius_m", 0, 1, look.emitRadius);
    r.number(pl, "plume", "rise_m_s", 0, 10, look.rise);
    r.number(pl, "plume", "rise_random", 0, 1, look.riseRandom);
    r.number(pl, "plume", "buoyancy_m_s2", 0, 10, look.buoyancy);
    r.number(pl, "plume", "damping", 0, 10, look.damping);
    r.number(pl, "plume", "turbulence_strength", 0, 10, look.turbStrength);
    r.number(pl, "plume", "turbulence_scale", 0.01, 20, look.turbScale);
    r.number(pl, "plume", "size_start_m", 0.001, 2, look.sizeStart);
    r.number(pl, "plume", "size_end_m", 0.001, 2, look.sizeEnd);
    r.number(pl, "plume", "opacity", 0, 1, look.opacity);
    r.colour(pl, "plume", "colour", look.colour);

    const Dictionary fv = r.section("fog_volume");
    r.number(fv, "fog_volume", "radius_m", 0.01, 5, look.fogRadius);
    r.number(fv, "fog_volume", "height_m", 0.01, 5, look.fogHeight);
    r.number(fv, "fog_volume", "lift_m", 0, 5, look.fogLift);
    r.number(fv, "fog_volume", "density_per_intensity", 0, 100, look.fogDensity);
    r.number(fv, "fog_volume", "edge_fade", 0.01, 4, look.fogEdge);
    r.colour(fv, "fog_volume", "albedo", look.fogAlbedo);

    const Dictionary rh = r.section("room_haze");
    r.number(rh, "room_haze", "start_permille", 0, 999, look.hazeStart);
    r.number(rh, "room_haze", "density_per_humidity", 0, 10, look.hazeGain);

    const Dictionary wa = r.section("water");
    r.number(wa, "water", "density_g_cm3", 0.1, 20, look.waterDensity);
    r.number(wa, "water", "roughness", 0, 1, look.waterRoughness);
    r.colour(wa, "water", "colour", look.waterColour);

    const Dictionary vl = r.section("vessel_look");
    r.number(vl, "vessel_look", "wall_m", 0.0005, 0.05, look.wall);
    r.number(vl, "vessel_look", "floor_m", 0.0005, 0.05, look.floorThickness);
    r.number(vl, "vessel_look", "lip_over_m", 0, 0.01, look.lipOver);
    r.number(vl, "vessel_look", "lip_height_m", 0.0005, 0.02, look.lipHeight);
    r.number(vl, "vessel_look", "handle_length_m", 0, 1, look.handleLength);
    r.number(vl, "vessel_look", "handle_width_m", 0.001, 0.2, look.handleWidth);
    r.number(vl, "vessel_look", "handle_height_m", 0.001, 0.1, look.handleHeight);
    r.number(vl, "vessel_look", "metallic", 0, 1, look.metallic);
    r.number(vl, "vessel_look", "metal_roughness", 0, 1, look.metalRoughness);
    r.colour(vl, "vessel_look", "metal_colour", look.metalColour);
    r.colour(vl, "vessel_look", "handle_colour", look.handleColour);

    const Dictionary hl = r.section("hob_look");
    r.number(hl, "hob_look", "ring_inner_m", 0.01, 1, look.ringInner);
    r.number(hl, "hob_look", "ring_outer_m", 0.01, 1, look.ringOuter);
    r.number(hl, "hob_look", "glow_energy", 0, 64, look.glowEnergy);
    r.number(hl, "hob_look", "glow_steps", 1, 3600, look.glowSteps);
    r.number(hl, "hob_look", "light_energy", 0, 16, look.lightEnergy);
    r.number(hl, "hob_look", "light_range_m", 0.05, 5, look.lightRange);
    r.colour(hl, "hob_look", "glow_colour", look.glowColour);
    r.colour(hl, "hob_look", "off_colour", look.ringOff);
    if (look.ringInner >= look.ringOuter)
        r.fail("hob_look.ring_inner_m must be below ring_outer_m");

    const Dictionary bu = r.section("bubbles");
    r.whole(bu, "bubbles", "particles_max", 0, 1024, look.bubbles);
    r.number(bu, "bubbles", "size_m", 0.0005, 0.1, look.bubbleSize);
    r.number(bu, "bubbles", "lifetime_s", 0.05, 10, look.bubbleLife);
    r.number(bu, "bubbles", "rise_m_s", 0, 5, look.bubbleRise);
    r.number(bu, "bubbles", "opacity", 0, 1, look.bubbleOpacity);

    const Dictionary fb = r.section("fallback");
    r.whole(fb, "fallback", "particles_max", 1, 4096, look.fbParticles);
    r.number(fb, "fallback", "size_scale", 0.1, 10, look.fbSize);
    r.number(fb, "fallback", "opacity_scale", 0.1, 10, look.fbOpacity);
    r.number(fb, "fallback", "haze_density_per_humidity", 0, 10, look.fbHaze);

    if (!r.error.is_empty())
    {
        UtilityFunctions::push_error("steam: ", path, ": ", r.error, "; no plume");
        return false;
    }
    return true;
}

bool SteamPlume::configure(SimRoom* room)
{
    m_room = room;
    if (!load(m_look))
        return false;

    // The vessel's opening comes from the prop file the simulation was built from.
    const String propFile = ProjectSettings::get_singleton()
                                ->globalize_path("res://")
                                .path_join("../../content/props")
                                .simplify_path()
                                .path_join(String(m_propId.c_str()))
                                .path_join("prop.json");
    if (!FileAccess::file_exists(propFile))
    {
        UtilityFunctions::push_warning("steam: no prop file ", propFile, "; no plume");
        return false;
    }
    const Variant parsed = JSON::parse_string(FileAccess::get_file_as_string(propFile));
    const Dictionary cont = aspectOf(parsed, "container");
    const Dictionary opening = cont.get("opening", Dictionary());
    const Array at = opening.get("at", Array());
    const Array dir = opening.get("direction", Array());
    if (at.size() != 3 || dir.size() != 3)
    {
        UtilityFunctions::push_error("steam: ", propFile, " has no aspects.container.opening; no plume");
        return false;
    }
    m_openingAt = Vector3(at[0], at[1], at[2]);
    m_openingDir = Vector3(dir[0], dir[1], dir[2]).normalized();
    m_capacityG = static_cast<double>(cont.get("capacity_g", 0.0));
    m_panHalf = bodyHalf(parsed);
    {
        const String hobFile = propFile.get_base_dir().get_base_dir().path_join("hob").path_join("prop.json");
        if (FileAccess::file_exists(hobFile))
            m_hobHalf = bodyHalf(JSON::parse_string(FileAccess::get_file_as_string(hobFile)));
    }
    if (m_room->prop_node(String(m_propId.c_str())) == nullptr)
    {
        UtilityFunctions::push_warning("steam: the room has no ", String(m_propId.c_str()), "; no plume");
        return false;
    }

    m_forwardPlus = RenderingServer::get_singleton()->get_current_rendering_method() == "forward_plus";
    build();
    set_physics_process_priority(10); // after the room has stepped
    return true;
}

void SteamPlume::build()
{
    const Look& L = m_look;
    const double sizeScale = m_forwardPlus ? 1.0 : L.fbSize;
    const int amount = m_forwardPlus ? L.particles : L.fbParticles;
    const Ref<Texture2D> puff = puffTexture();
    const float hx = m_panHalf.x;
    const float hy = m_panHalf.y;
    const float wall = static_cast<float>(L.wall);
    const float floorT = static_cast<float>(L.floorThickness);

    // Local frame of the vessel's opening: the emitters point along the opening's direction.
    {
        const Vector3 y = m_openingDir;
        const Vector3 ref = std::abs(y.y) > 0.99f ? Vector3(1, 0, 0) : Vector3(0, 1, 0);
        const Vector3 x = ref.cross(y).normalized();
        const Vector3 z = x.cross(y).normalized();
        m_aimLocal = Basis(x, y, z);
    }
    const float inner = hx - wall;
    m_innerAreaM2 = 3.141592653589793 * inner * inner;
    m_panDecor = memnew(Node3D);
    m_panDecor->set_name("PanDecor");
    add_child(m_panDecor);
    if (Node3D* original = m_room->prop_node(String(m_propId.c_str())))
        original->set_visible(false);
    {
        Ref<StandardMaterial3D> metal;
        metal.instantiate();
        metal->set_albedo(L.metalColour);
        metal->set_metallic(static_cast<float>(L.metallic));
        metal->set_roughness(static_cast<float>(L.metalRoughness));
        Ref<StandardMaterial3D> lip;
        lip.instantiate();
        lip->set_albedo(L.metalColour.lightened(0.15f));
        lip->set_metallic(static_cast<float>(L.metallic));
        lip->set_roughness(static_cast<float>(L.metalRoughness * 0.6));
        Ref<StandardMaterial3D> grip;
        grip.instantiate();
        grip->set_albedo(L.handleColour);
        grip->set_roughness(0.6f);
        roundPiece(m_panDecor, hx, floorT, -hy + floorT * 0.5f, metal);
        const float wallH = 2.0f * hy - floorT;
        roundPiece(m_panDecor, hx, wallH, floorT * 0.5f, metal, true);
        roundPiece(m_panDecor, inner, wallH, floorT * 0.5f, metal, true, true);

        const float over = static_cast<float>(L.lipOver);
        const float lh = static_cast<float>(L.lipHeight);
        Ref<TorusMesh> roll;
        roll.instantiate();
        roll->set_inner_radius(inner - over);
        roll->set_outer_radius(hx + over);
        auto* rim = memnew(MeshInstance3D);
        rim->set_name("Rim");
        rim->set_mesh(roll);
        rim->set_material_override(lip);
        rim->set_scale(Vector3(1, lh / (wall + 2 * over), 1));
        rim->set_position(Vector3(0, hy - lh * 0.5f, 0));
        m_panDecor->add_child(rim);
        // The handle: a metal bracket and a dark grip, out along +x.
        const float hl = static_cast<float>(L.handleLength);
        const float hw = static_cast<float>(L.handleWidth);
        const float hh = static_cast<float>(L.handleHeight);
        const float handleY = hy - hh * 0.5f - 0.001f;
        boxPiece(m_panDecor, Vector3(0.03f, hh * 0.7f, hw * 0.6f), Vector3(hx + 0.015f, handleY, 0), metal);
        boxPiece(m_panDecor, Vector3(hl, hh, hw), Vector3(hx + 0.03f + hl * 0.5f, handleY + 0.002f, 0), grip);
    }

    // The steam: soft puffs that rise, grow, curl in noise and fade. World-space, so wisps stay behind
    // if the vessel is carried off.
    m_steam = memnew(GPUParticles3D);
    m_steam->set_name("Steam");
    m_steam->set_amount(amount);
    m_steam->set_lifetime(L.lifeSat);
    m_steam->set_use_local_coordinates(false);
    m_steam->set_fixed_fps(60);
    m_steam->set_use_fixed_seed(true);
    m_steam->set_seed(7);
    m_steam->set_interpolate(false);
    m_steam->set_amount_ratio(0.0f);
    m_steam->set_visibility_aabb(AABB(Vector3(-1.5f, -0.5f, -1.5f), Vector3(3.0f, 3.5f, 3.0f)));
    m_steam->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);

    Ref<QuadMesh> quad;
    quad.instantiate();
    quad->set_size(Vector2(1.0f, 1.0f));
    m_steamMaterial = billboardMaterial(puff);
    quad->set_material(m_steamMaterial);
    m_steam->set_draw_pass_mesh(0, quad);

    m_steamProcess.instantiate();
    m_steamProcess->set_emission_shape(ParticleProcessMaterial::EMISSION_SHAPE_SPHERE);
    m_steamProcess->set_emission_sphere_radius(static_cast<float>(L.emitRadius));
    m_steamProcess->set_direction(Vector3(0, 1, 0));
    m_steamProcess->set_spread(14.0f);
    m_steamProcess->set_param_min(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY,
                                  static_cast<float>(L.rise * (1.0 - L.riseRandom)));
    m_steamProcess->set_param_max(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, static_cast<float>(L.rise));
    m_steamProcess->set_gravity(Vector3(0, static_cast<float>(L.buoyancy), 0));
    m_steamProcess->set_param_min(ParticleProcessMaterial::PARAM_DAMPING, static_cast<float>(L.damping));
    m_steamProcess->set_param_max(ParticleProcessMaterial::PARAM_DAMPING, static_cast<float>(L.damping));
    m_steamProcess->set_turbulence_enabled(true);
    m_steamProcess->set_turbulence_noise_strength(static_cast<float>(L.turbStrength));
    m_steamProcess->set_turbulence_noise_scale(static_cast<float>(L.turbScale));
    m_steamProcess->set_turbulence_noise_speed(Vector3(0, -0.12f, 0));
    m_steamProcess->set_param_min(ParticleProcessMaterial::PARAM_SCALE, static_cast<float>(L.sizeStart * sizeScale));
    m_steamProcess->set_param_max(ParticleProcessMaterial::PARAM_SCALE, static_cast<float>(L.sizeStart * sizeScale * 1.4));
    // Grow from the start size to the end size over a lifetime: a curve of the ratio.
    Ref<Curve> grow;
    grow.instantiate();
    const float ratio = static_cast<float>(L.sizeEnd / L.sizeStart);
    grow->set_max_value(std::max(1.0f, ratio * 1.1f));
    grow->add_point(Vector2(0.0f, 1.0f));
    grow->add_point(Vector2(1.0f, ratio));
    Ref<CurveTexture> growTex;
    growTex.instantiate();
    growTex->set_curve(grow);
    m_steamProcess->set_param_texture(ParticleProcessMaterial::PARAM_SCALE, growTex);
    // Fade in fast, thin out slowly.
    Ref<Gradient> fade;
    fade.instantiate();
    PackedFloat32Array offs;
    offs.push_back(0.0f);
    offs.push_back(0.12f);
    offs.push_back(1.0f);
    PackedColorArray cols;
    const Color c = L.colour;
    const float a = static_cast<float>(L.opacity * (m_forwardPlus ? 1.0 : L.fbOpacity));
    cols.push_back(Color(c.r, c.g, c.b, 0.0f));
    cols.push_back(Color(c.r, c.g, c.b, a));
    cols.push_back(Color(c.r, c.g, c.b, 0.0f));
    fade->set_offsets(offs);
    fade->set_colors(cols);
    Ref<GradientTexture1D> ramp;
    ramp.instantiate();
    ramp->set_gradient(fade);
    m_steamProcess->set_color_ramp(ramp);
    m_steam->set_process_material(m_steamProcess);
    m_steam->set_transform(Transform3D(m_aimLocal, m_openingAt + m_openingDir * 0.01f));
    m_panDecor->add_child(m_steam);

    // Bubbles on the water while it boils.
    if (L.bubbles > 0)
    {
        m_bubbles = memnew(GPUParticles3D);
        m_bubbles->set_name("Bubbles");
        m_bubbles->set_amount(L.bubbles);
        m_bubbles->set_lifetime(L.bubbleLife);
        m_bubbles->set_use_local_coordinates(false);
        m_bubbles->set_fixed_fps(60);
        m_bubbles->set_use_fixed_seed(true);
        m_bubbles->set_seed(11);
        m_bubbles->set_interpolate(false);
        m_bubbles->set_amount_ratio(0.0f);
        m_bubbles->set_visibility_aabb(AABB(Vector3(-0.5f, -0.2f, -0.5f), Vector3(1.0f, 0.6f, 1.0f)));
        m_bubbles->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        Ref<QuadMesh> bq;
        bq.instantiate();
        bq->set_size(Vector2(1.0f, 1.0f));
        Ref<StandardMaterial3D> bm = billboardMaterial(puff);
        bq->set_material(bm);
        m_bubbles->set_draw_pass_mesh(0, bq);
        Ref<ParticleProcessMaterial> bp;
        bp.instantiate();
        bp->set_emission_shape(ParticleProcessMaterial::EMISSION_SHAPE_RING);
        bp->set_emission_ring_axis(Vector3(0, 1, 0));
        bp->set_emission_ring_height(0.0f);
        bp->set_emission_ring_inner_radius(0.0f);
        bp->set_emission_ring_radius(std::max(0.0f, inner - 0.01f));
        bp->set_direction(Vector3(0, 1, 0));
        bp->set_spread(25.0f);
        bp->set_param_min(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, 0.0f);
        bp->set_param_max(ParticleProcessMaterial::PARAM_INITIAL_LINEAR_VELOCITY, static_cast<float>(L.bubbleRise));
        bp->set_gravity(Vector3(0, 0, 0));
        bp->set_param_min(ParticleProcessMaterial::PARAM_SCALE, static_cast<float>(L.bubbleSize * 0.5));
        bp->set_param_max(ParticleProcessMaterial::PARAM_SCALE, static_cast<float>(L.bubbleSize));
        Ref<Gradient> bf;
        bf.instantiate();
        PackedFloat32Array bo;
        bo.push_back(0.0f);
        bo.push_back(0.2f);
        bo.push_back(1.0f);
        PackedColorArray bc;
        const float ba = static_cast<float>(L.bubbleOpacity);
        bc.push_back(Color(1, 1, 1, 0.0f));
        bc.push_back(Color(1, 1, 1, ba));
        bc.push_back(Color(1, 1, 1, 0.0f));
        bf->set_offsets(bo);
        bf->set_colors(bc);
        Ref<GradientTexture1D> br;
        br.instantiate();
        br->set_gradient(bf);
        bp->set_color_ramp(br);
        m_bubbles->set_process_material(bp);
        m_panDecor->add_child(m_bubbles);
    }

    // The water: a thin reflective slab inside the walls. Its height is the measured water over the
    // pan's inner area; see apply().
    {
        Ref<StandardMaterial3D> wm;
        wm.instantiate();
        wm->set_albedo(L.waterColour);
        wm->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
        wm->set_roughness(static_cast<float>(L.waterRoughness));
        wm->set_metallic(0.0f);
        wm->set_specular(1.0f);
        m_water = roundPiece(m_panDecor, inner, 0.0008f, 0, wm);
        m_water->set_name("Water");
        m_water->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        m_water->set_visible(false);
    }

    // The hob: an element ring on the hob's top face that glows when the hob is switched on, and a
    // small warm light. The hob's own box stays as the body. Visual only.
    if (Node3D* hobNode = m_room->prop_node("hob"))
    {
        (void)hobNode;
        m_hobDecor = memnew(Node3D);
        m_hobDecor->set_name("HobDecor");
        add_child(m_hobDecor);
        Ref<TorusMesh> torus;
        torus.instantiate();
        torus->set_inner_radius(static_cast<float>(L.ringInner));
        torus->set_outer_radius(static_cast<float>(L.ringOuter));
        torus->set_rings(48);
        torus->set_ring_segments(10);
        m_ringMaterial.instantiate();
        m_ringMaterial->set_albedo(L.ringOff);
        m_ringMaterial->set_roughness(0.5f);
        m_ringMaterial->set_emission(L.glowColour);
        m_ringMaterial->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
        m_ringMaterial->set_emission_energy_multiplier(0.0f);
        m_ring = memnew(MeshInstance3D);
        m_ring->set_name("Ring");
        m_ring->set_mesh(torus);
        m_ring->set_material_override(m_ringMaterial);
        m_ring->set_scale(Vector3(1.0f, 0.3f, 1.0f));
        m_ring->set_position(Vector3(0, m_hobHalf.y + 0.0005f, 0));
        m_ring->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        m_hobDecor->add_child(m_ring);
        m_hobLight = memnew(OmniLight3D);
        m_hobLight->set_name("Glow");
        m_hobLight->set_color(L.glowColour);
        m_hobLight->set_param(Light3D::PARAM_RANGE, static_cast<float>(L.lightRange));
        m_hobLight->set_param(Light3D::PARAM_ENERGY, 0.0f);
        m_hobLight->set_shadow(false);
        m_hobLight->set_position(Vector3(0, m_hobHalf.y + 0.04f, 0));
        m_hobLight->set_visible(false);
        m_hobDecor->add_child(m_hobLight);
    }

    // The local fog volume (Forward+ only: other renderers have no volumetric fog), and the room's
    // haze term on the shared environment.
    if (m_forwardPlus)
    {
        m_fogMaterial.instantiate();
        m_fogMaterial->set_albedo(L.fogAlbedo);
        m_fogMaterial->set_density(0.0f);
        m_fogMaterial->set_edge_fade(static_cast<float>(L.fogEdge));
        m_fogVolume = memnew(FogVolume);
        m_fogVolume->set_name("FogVolume");
        m_fogVolume->set_shape(RenderingServer::FOG_VOLUME_SHAPE_ELLIPSOID);
        m_fogVolume->set_size(Vector3(static_cast<float>(L.fogRadius * 2.0), static_cast<float>(L.fogHeight),
                                      static_cast<float>(L.fogRadius * 2.0)));
        m_fogVolume->set_material(m_fogMaterial);
        m_panDecor->add_child(m_fogVolume);
    }
    if (Node* env = get_tree() ? get_tree()->get_root()->find_child("Environment", true, false) : nullptr)
        if (auto* we = Object::cast_to<WorldEnvironment>(env))
            m_environment = we->get_environment();
    if (m_environment.is_valid())
    {
        m_baseFogDensity = m_forwardPlus ? m_environment->get_volumetric_fog_density() : 0.0;
        if (!m_forwardPlus)
        {
            m_environment->set_fog_enabled(true);
            m_environment->set_fog_density(0.0f);
            m_environment->set_fog_light_color(Color(0.86f, 0.88f, 0.92f));
        }
    }
}

void SteamPlume::sample()
{
    const String id = String(m_propId.c_str());
    const int64_t rate = m_room->measure("evaporated_mg:" + id);
    const int64_t holder = m_room->measure("holder:" + id);
    const int64_t waterMc = m_room->measure("water_mc:" + id);
    const int64_t boil = m_room->measure("boiling:" + id);
    const int64_t rh = m_room->measure("humidity_permille");
    m_hasVessel = rate != kUnknown && holder != kUnknown;
    m_waterNow = holder == kUnknown ? 0.0 : static_cast<double>(holder);
    m_waterFull = std::max(m_waterFull, m_waterNow);
    m_boiling = boil == 1;
    m_glow += ((m_room->hob_state() == 1 ? 1.0 : 0.0) - m_glow) / m_look.glowSteps;
    m_humidity = rh == kUnknown ? 0.0 : std::clamp(static_cast<double>(rh) / 1000.0, 0.0, 1.0);

    double target = 0.0;
    if (m_hasVessel)
    {
        target = std::clamp(static_cast<double>(rate) / m_look.fullRate, 0.0, 1.0);
        if (waterMc != kUnknown)
        {
            const double warm = (static_cast<double>(waterMc) / 1000.0 - m_look.warmStartC) / (100.0 - m_look.warmStartC);
            target = std::max(target, std::clamp(warm, 0.0, 1.0) * m_look.warmMax);
        }
    }
    // One exponential step per simulation step, so the drawn value depends on steps and not on frames.
    m_intensity += (target - m_intensity) / m_look.smoothing;
    if (m_intensity < 1e-4)
        m_intensity = 0.0;
}

void SteamPlume::_physics_process(double)
{
    if (!m_room || !m_room->has_world())
        return;
    const uint64_t step = static_cast<uint64_t>(m_room->step_count());
    if (step == m_lastStep)
        return;
    m_lastStep = step;
    sample();
}

void SteamPlume::_process(double)
{
    if (!m_room || !m_hasVessel)
        return;
    apply();
}

void SteamPlume::apply()
{
    const Look& L = m_look;
    const Dictionary t = m_room->prop_transform(String(m_propId.c_str()));
    if (t.is_empty())
        return;
    m_panDecor->set_transform(t["transform"]);
    if (m_hobDecor)
    {
        const Dictionary ht = m_room->prop_transform("hob");
        if (!ht.is_empty())
            m_hobDecor->set_transform(ht["transform"]);
    }

    // Persistence: close to saturation the steam lingers and spreads; in dry air it thins fast.
    const double damp = smooth01(m_humidity * 1000.0, L.persistStart, L.persistFull);
    const double life = L.lifeDry + (L.lifeSat - L.lifeDry) * damp;
    const double spread = L.spreadDry + (L.spreadSat - L.spreadDry) * damp;
    const double alpha = L.alphaDry + (L.alphaSat - L.alphaDry) * damp;
    const bool on = m_intensity > 0.0;
    const float scaleMul = static_cast<float>(m_forwardPlus ? 1.0 : L.fbSize);

    // Sample in world space. The fog volume is a child of the moving pan.
    const Vector3 wind = on ? m_room->air_velocity(m_panDecor->to_global(m_openingAt)) : Vector3();
    const Vector3 draft = wind.limit_length(static_cast<float>(L.rise));
    m_steamProcess->set_gravity(Vector3(0, static_cast<float>(L.buoyancy), 0) +
                                draft / static_cast<float>(life));
    m_steam->set_emitting(on);
    m_steam->set_amount_ratio(static_cast<float>(std::clamp(m_intensity, 0.0, 1.0)));
    if (std::abs(life - m_lifeApplied) > 0.02 * life)
    {
        m_steam->set_lifetime(life);
        m_lifeApplied = life;
    }
    m_steamProcess->set_param_min(ParticleProcessMaterial::PARAM_SCALE, static_cast<float>(L.sizeStart * spread) * scaleMul);
    m_steamProcess->set_param_max(ParticleProcessMaterial::PARAM_SCALE,
                                  static_cast<float>(L.sizeStart * spread * 1.4) * scaleMul);
    m_steamMaterial->set_albedo(Color(1, 1, 1, static_cast<float>(alpha)));

    const Vector3 mouth = m_openingAt;
    if (m_fogVolume)
    {
        const double h = L.fogHeight * spread;
        m_fogVolume->set_size(Vector3(static_cast<float>(L.fogRadius * 2.0 * spread), static_cast<float>(h),
                                      static_cast<float>(L.fogRadius * 2.0 * spread)));
        const Vector3 localWind = m_panDecor->get_global_transform().basis.xform_inv(draft);
        m_fogVolume->set_position(mouth + m_openingDir * static_cast<float>(L.fogLift * spread) +
                                  localWind * static_cast<float>(life * 0.25));
        m_fogMaterial->set_density(static_cast<float>(L.fogDensity * m_intensity * alpha));
        m_fogVolume->set_visible(m_intensity > 0.0);
    }

    // Water level: the measured water (mg, 1 mg of water is 1e-3 g) over the pan's inner floor. The
    // slab stays inside the rim whatever the reading.
    const double grams = m_waterNow / 1000.0;
    const double depth = grams / L.waterDensity * 1e-6 / m_innerAreaM2; // m
    const double maxDepth = 2.0 * m_panHalf.y - L.floorThickness - 0.001;
    const float surface = static_cast<float>(-m_panHalf.y + L.floorThickness + std::min(depth, maxDepth));
    m_water->set_visible(m_waterNow > 0.0);
    m_water->set_position(Vector3(0, surface - 0.0004f, 0));
    if (m_bubbles)
    {
        m_bubbles->set_transform(Transform3D(m_aimLocal, Vector3(0, surface + 0.001f, 0)));
        m_bubbles->set_emitting(m_boiling && m_waterNow > 0.0);
        m_bubbles->set_amount_ratio(m_boiling ? static_cast<float>(std::clamp(0.35 + 0.65 * m_intensity, 0.0, 1.0)) : 0.0f);
    }

    // The hob's ring and light follow the switch (eased per step in sample()).
    if (m_ring)
    {
        const float g = static_cast<float>(m_glow);
        m_ringMaterial->set_albedo(L.ringOff.lerp(Color(0.5f, 0.1f, 0.03f), g));
        m_ringMaterial->set_emission_energy_multiplier(g * static_cast<float>(L.glowEnergy));
        m_hobLight->set_param(Light3D::PARAM_ENERGY, g * static_cast<float>(L.lightEnergy));
        m_hobLight->set_visible(g > 0.01f);
    }

    // Room haze: a base value (from the environment resource) plus a term from the room's humidity.
    if (m_environment.is_valid())
    {
        const double over = std::max(0.0, m_humidity * 1000.0 - L.hazeStart) / (1000.0 - L.hazeStart);
        if (m_forwardPlus)
            m_environment->set_volumetric_fog_density(static_cast<float>(m_baseFogDensity + L.hazeGain * over));
        else
            m_environment->set_fog_density(static_cast<float>(L.fbHaze * over));
    }
}
