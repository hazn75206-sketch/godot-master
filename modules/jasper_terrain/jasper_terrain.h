#pragma once

#include "core/templates/vector.h"
#include "core/variant/variant.h"
#include "scene/3d/node_3d.h"
#include "scene/resources/material.h"
#include "scene/resources/mesh.h"

class CollisionShape3D;
class MeshInstance3D;
class StaticBody3D;

class JasperTerrain : public Node3D {
	GDCLASS(JasperTerrain, Node3D);

	Vector2 terrain_size = Vector2(200.0, 200.0);
	int resolution = 96;
	float max_height = 30.0f;
	int terrain_seed = 1337;
	float frequency = 0.018f;
	int octaves = 5;
	float lacunarity = 2.0f;
	float gain = 0.5f;
	bool generate_collision = true;

	Color sand_color = Color(0.76, 0.68, 0.46);
	Color grass_color = Color(0.24, 0.45, 0.18);
	Color rock_color = Color(0.42, 0.40, 0.36);
	Color snow_color = Color(0.92, 0.94, 0.97);
	float snow_line = 0.72f;
	float rock_slope = 0.32f;

	Vector<float> heights;

	MeshInstance3D *mesh_instance = nullptr;
	StaticBody3D *collision_body = nullptr;
	CollisionShape3D *collision_shape_node = nullptr;
	Ref<ArrayMesh> terrain_mesh;
	Ref<StandardMaterial3D> terrain_material;

	static uint32_t _hash_u32(uint32_t p_value);
	float _hash2(int p_x, int p_z, int p_seed) const;
	float _value_noise(float p_x, float p_z, int p_seed) const;
	float _fbm(float p_x, float p_z) const;
	void _generate_heights();
	void _rebuild();
	void _mark_changed();
	Color _color_for_vertex(float p_height, float p_slope) const;

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	void set_terrain_size(const Vector2 &p_size);
	Vector2 get_terrain_size() const;
	void set_resolution(int p_resolution);
	int get_resolution() const;
	void set_max_height(float p_height);
	float get_max_height() const;
	void set_seed(int p_seed);
	int get_seed() const;
	void set_frequency(float p_frequency);
	float get_frequency() const;
	void set_octaves(int p_octaves);
	int get_octaves() const;
	void set_generate_collision(bool p_enabled);
	bool is_generate_collision_enabled() const;

	void set_sand_color(const Color &p_color);
	Color get_sand_color() const;
	void set_grass_color(const Color &p_color);
	Color get_grass_color() const;
	void set_rock_color(const Color &p_color);
	Color get_rock_color() const;
	void set_snow_color(const Color &p_color);
	Color get_snow_color() const;
	void set_snow_line(float p_value);
	float get_snow_line() const;
	void set_rock_slope(float p_value);
	float get_rock_slope() const;

	void regenerate();
	void set_height_data(const PackedFloat32Array &p_heights);
	PackedFloat32Array get_height_data() const;
	float get_height_at(float p_x, float p_z) const;
	Vector3 get_normal_at(float p_x, float p_z) const;

	JasperTerrain();
};
