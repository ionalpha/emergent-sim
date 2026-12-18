#pragma once

#include "sim/sim.h"

#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector3.hpp>

// How simulation objects look. Presentation only: nothing here reads or writes simulation state
// beyond the object descriptions the host is already handed.
//
// Nothing about the look is decided in C++. An object's material is the one its prop names in
// content/props/<prop>/prop.json; the textures are that material's `visual` block in
// content/materials/<id>/material.json. The host's own choices are read from two files:
//
//   hosts/godot/look/object_looks.json   per prop: texture tile scale, tint, roughness
//   hosts/godot/look/room_shell.json     floor, wall, ceiling, window and door
//
// The environment, sky, fog, global illumination and lights are Godot resources in main.tscn.
namespace look
{
// Drops the cached look files and materials. Called when the extension unloads, while the
// rendering server still exists to free their textures.
void releaseCaches();

// Applies the material for a simulation object to a mesh. `propId` is the prop the object was
// placed from (sim_world_object_prop), empty for a character. Dynamic objects are kept out of the
// static global-illumination voxels so a crate sliding about does not re-voxelise the room.
// centreHeight is the prop centre above the floor in metres, used for pipe runs.
void styleMesh(godot::GeometryInstance3D* mesh, const SimObjectInfo& info, const godot::String& propId,
               float centreHeight);

// The node for one piece of the room's shell (floor, ceiling, wall). Walls that hold an opening are
// built with CSG so the opening is a real hole you can see through. Visual only: collision stays
// the simulation's solid boxes, so a window or doorway stops a character like any other wall.
// position is the initial centre in metres. roomSize is the heat grid span used to identify wall sides.
godot::Node3D* shellPiece(const SimObjectInfo& info, const godot::Vector3& position, const godot::Vector3& roomSize);
} // namespace look
