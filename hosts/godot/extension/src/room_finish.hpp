#pragma once

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/surface_tool.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

namespace look
{
// One static surface per finish per wall. Local X runs along the wall, Y up,
// Z into the room. Each strip follows a section of (height, projection) pairs.
class FinishBatch
{
    godot::Ref<godot::SurfaceTool> mesh;
    bool empty = true;

    void face(godot::Vector3 a, godot::Vector3 b, godot::Vector3 c, godot::Vector3 d)
    {
        const auto normal = (c - a).cross(b - a).normalized();
        const auto tangent = (d - a).normalized();
        mesh->set_normal(normal);
        mesh->set_tangent(godot::Plane(tangent, 1.0f));
        for (const auto& v : {a, b, c, a, c, d})
        {
            mesh->set_uv(godot::Vector2(v.dot(tangent), v.dot(normal.cross(tangent))));
            mesh->add_vertex(v);
        }
        empty = false;
    }

public:
    FinishBatch()
    {
        mesh.instantiate();
        mesh->begin(godot::Mesh::PRIMITIVE_TRIANGLES);
    }

    // A 45 degree cut at each room corner meets the adjacent wall at any profile depth.
    void strip(float left, float right, float y, float unit, std::initializer_list<godot::Vector2> section,
               bool mitreLeft, bool mitreRight)
    {
        auto point = [&](float x, godot::Vector2 p, float slope) {
            return godot::Vector3(x + slope * p.y * unit, y + p.x * unit, p.y * unit);
        };
        const float leftSlope = mitreLeft ? 1.0f : 0.0f;
        const float rightSlope = mitreRight ? -1.0f : 0.0f;
        auto previous = *section.begin();
        for (auto it = section.begin() + 1; it != section.end(); ++it)
        {
            face(point(left, previous, leftSlope), point(left, *it, leftSlope),
                 point(right, *it, rightSlope), point(right, previous, rightSlope));
            previous = *it;
        }
    }

    void block(float x, float y, float z, float width, float height, float depth)
    {
        const float l = x - width / 2, r = x + width / 2;
        const float b = y - height / 2, t = y + height / 2;
        const float back = z - depth / 2, front = z + depth / 2;
        strip(l, r, 0, 1, {{b, back}, {b, front}, {t, front}, {t, back}, {b, back}}, false, false);
        face({l, b, back}, {l, t, back}, {l, t, front}, {l, b, front});
        face({r, b, front}, {r, t, front}, {r, t, back}, {r, b, back});
    }

    void pipe(float x, float bottom, float top, float radius)
    {
        constexpr int sides = 12;
        auto rim = [&](int i, float y) {
            const float angle = static_cast<float>(i % sides) * 6.283185307f / sides;
            return godot::Vector3(x + radius * std::sin(angle), y, radius * std::cos(angle));
        };
        for (int i = 0; i < sides; ++i)
            face(rim(i, bottom), rim(i, top), rim(i + 1, top), rim(i + 1, bottom));
        for (int i = 1; i < sides - 1; i += 2)
        {
            face(rim(0, top), rim(i + 2, top), rim(i + 1, top), rim(i, top));
            face(rim(0, bottom), rim(i, bottom), rim(i + 1, bottom), rim(i + 2, bottom));
        }
    }

    void attach(godot::Node3D* parent, const char* name, const godot::Transform3D& transform,
                const godot::Ref<godot::Material>& material)
    {
        if (empty)
            return;
        auto* part = memnew(godot::MeshInstance3D);
        part->set_name(name);
        part->set_transform(transform);
        mesh->index();
        part->set_mesh(mesh->commit());
        part->set_material_override(material);
        parent->add_child(part);
    }
};

// All dimensions scale from the shell's frame width. A standard frame is 60 mm.
struct WallFinish
{
    FinishBatch wood;
    FinishBatch paint;
    std::vector<godot::Vector2> gaps;

    void perimeter(float half, float height, float f)
    {
        paint.strip(-half, half, height, f,
                    {{-1, 0}, {-1, 0.26f}, {-0.92f, 0.34f}, {-0.8f, 0.34f}, {-0.8f, 0.24f},
                     {-0.64f, 0.24f}, {-0.35f, 0.46f}, {-0.3f, 0.62f}, {-0.1f, 0.62f}, {0, 0.7f}},
                    true, true);
        std::sort(gaps.begin(), gaps.end(), [](auto a, auto b) { return a.x < b.x; });
        float from = -half;
        auto skirting = [&](float end) {
            if (end > from)
                wood.strip(from, end, 0, f,
                           {{0, 0.26f}, {1.37f, 0.26f}, {1.42f, 0.21f}, {1.48f, 0.21f},
                            {1.52f, 0.31f}, {1.61f, 0.31f}, {1.67f, 0.24f}, {1.67f, 0}},
                           from == -half, end == half);
        };
        for (const auto& gap : gaps)
        {
            skirting(gap.x);
            from = std::max(from, gap.y);
        }
        skirting(half);
    }

    void casing(float x, float bottom, float width, float top, float f, float thickness, bool door)
    {
        const float span = width + 2 * f;
        if (door)
        {
            gaps.emplace_back(x - span / 2, x + span / 2);
            wood.block(x, f * 0.08f, -thickness / 2, width, f * 0.16f, thickness + 2 * f);
        }
        else
        {
            // Project the sill into the room and support its lip with a recessed apron.
            wood.block(x, bottom - f * 0.28f, f * 0.9f, span + f, f * 0.56f, f * 1.8f);
            wood.block(x, bottom - f * 1.06f, f * 0.2f, span, f, f * 0.4f);
        }
        for (float sign : {-1.0f, 1.0f})
        {
            const float edge = x + sign * (width + f) / 2;
            wood.block(edge, (top + bottom) / 2, f * 0.2f, f, top - bottom, f * 0.4f);
            wood.block(edge + sign * f * 0.32f, (top + bottom) / 2, f * 0.46f,
                       f * 0.16f, top - bottom, f * 0.12f);
        }
        wood.block(x, top + f / 2, f * 0.2f, span, f, f * 0.4f);
        wood.block(x, top + f * 0.82f, f * 0.46f, span, f * 0.16f, f * 0.12f);
    }
};
} // namespace look
