#include "jasper_terrain.h"

#include "core/error/error_macros.h"
#include "core/object/class_db.h"
#include "core/math/math_funcs.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/3d/physics/collision_shape_3d.h"
#include "scene/3d/physics/static_body_3d.h"
#include "scene/resources/3d/concave_polygon_shape_3d.h"
#include "scene/resources/mesh.h"
#include "scene/resources/material.h"

uint32_t JasperTerrain::_hash_u32(uint32_t p_value) {
	p_value ^= p_value >> 16;
	p_value *= 0x7feb352dU;
	p_value ^= p_value >> 15;
	p_value *= 0x846ca68bU;
	p_value ^= p_value >> 16;
	return p_value;
}

float JasperTerrain::_hash2(int p_x, int p_z, int p_seed) const {
	uint32_t h = _hash_u32((uint32_t)p_x * 374761393U + (uint32_t)p_z * 668265263U + (uint32_t)p_seed * 1442695041U);
	return (float)(h & 0xFFFFFFU) / (float)0xFFFFFFU;
}

float JasperTerrain::_value_noise(float p_x, float p_z, int p_seed) const {
	int ix = (int)Math::floor(p_x);
	int iz = (int)Math::floor(p_z);
	float fx = p_x - (float)ix;
	float fz = p_z - (float)iz;
	fx = fx * fx * (3.0f - 2.0f * fx);
	fz = fz * fz * (3.0f - 2.0f * fz);
	float a = _hash2(ix, iz, p_seed);
	float b = _hash2(ix + 1, iz, p_seed);
	float c = _hash2(ix, iz + 1, p_seed);
	float d = _hash2(ix + 1, iz + 1, p_seed);
	return Math::lerp(Math::lerp(a, b, fx), Math::lerp(c, d, fx), fz);
}

float JasperTerrain::_fbm(float p_x, float p_z) const {
	float value = 0.0f;
	float amplitude = 0.5f;
	float frequency_local = 1.0f;
	float total = 0.0f;
	int count = CLAMP(octaves, 1, 8);
	for (int i = 0; i < count; i++) {
		value += amplitude * _value_noise(p_x * frequency_local, p_z * frequency_local, terrain_seed + i * 101);
		total += amplitude;
		frequency_local *= lacunarity;
		amplitude *= gain;
	}
	return total > 0.0f ? value / total : 0.0f;
}

void JasperTerrain::_generate_heights() {
	int n = CLAMP(resolution, 4, 513);
	heights.resize(n * n);
	float seed_offset_x = (float)(terrain_seed % 997) * 0.173f;
	float seed_offset_z = (float)((terrain_seed / 7) % 991) * 0.219f;
	for (int z = 0; z < n; z++) {
		float vz = (float)z / (float)(n - 1) - 0.5f;
		for (int x = 0; x < n; x++) {
			float vx = (float)x / (float)(n - 1) - 0.5f;
			float noise = _fbm(vx * terrain_size.x * frequency + seed_offset_x, vz * terrain_size.y * frequency + seed_offset_z);
			noise = CLAMP(noise, 0.0f, 1.0f);
			heights.set(z * n + x, noise * max_height);
		}
	}
}

Color JasperTerrain::_color_for_vertex(float p_height, float p_slope) const {
	float h = max_height > 0.0f ? CLAMP(p_height / max_height, 0.0f, 1.0f) : 0.0f;
	Color base = sand_color.lerp(grass_color, Math::smoothstep(0.05f, 0.22f, h));
	float rock_amount = Math::smoothstep(rock_slope, rock_slope + 0.25f, p_slope);
	rock_amount = MAX(rock_amount, Math::smoothstep(0.45f, 0.68f, h) * 0.65f);
	base = base.lerp(rock_color, rock_amount);
	float snow_amount = Math::smoothstep(snow_line, snow_line + 0.08f, h) * (1.0f - Math::smoothstep(0.55f, 0.82f, p_slope));
	base = base.lerp(snow_color, snow_amount);
	return base;
}

void JasperTerrain::_rebuild() {
	int n = CLAMP(resolution, 4, 513);
	if (heights.size() != n * n) {
		_generate_heights();
	}
	if (heights.size() != n * n) {
		heights.resize(n * n);
	}

	PackedVector3Array vertices;
	PackedVector3Array normals;
	PackedColorArray colors;
	PackedInt32Array indices;
	vertices.resize(n * n);
	normals.resize(n * n);
	colors.resize(n * n);
	indices.resize((n - 1) * (n - 1) * 6);

	float dx = terrain_size.x / (float)(n - 1);
	float dz = terrain_size.y / (float)(n - 1);
	float half_x = terrain_size.x * 0.5f;
	float half_z = terrain_size.y * 0.5f;

	for (int z = 0; z < n; z++) {
		for (int x = 0; x < n; x++) {
			int idx = z * n + x;
			float h = heights[idx];
			float px = -half_x + (float)x * dx;
			float pz = -half_z + (float)z * dz;
			vertices.set(idx, Vector3(px, h, pz));

			int xl = MAX(x - 1, 0);
			int xr = MIN(x + 1, n - 1);
			int zd = MAX(z - 1, 0);
			int zu = MIN(z + 1, n - 1);
			float h_l = heights[z * n + xl];
			float h_r = heights[z * n + xr];
			float h_d = heights[zd * n + x];
			float h_u = heights[zu * n + x];
			float dhdx = (h_r - h_l) / ((float)(xr - xl) * dx);
			float dhdz = (h_u - h_d) / ((float)(zu - zd) * dz);
			Vector3 normal = Vector3(-dhdx, 1.0f, -dhdz).normalized();
			normals.set(idx, normal);
			float slope = 1.0f - normal.y;
			colors.set(idx, _color_for_vertex(h, slope));
		}
	}

	int tri = 0;
	for (int z = 0; z < n - 1; z++) {
		for (int x = 0; x < n - 1; x++) {
			int i0 = z * n + x;
			int i1 = z * n + x + 1;
			int i2 = (z + 1) * n + x;
			int i3 = (z + 1) * n + x + 1;
			indices.set(tri++, i0);
			indices.set(tri++, i2);
			indices.set(tri++, i1);
			indices.set(tri++, i1);
			indices.set(tri++, i2);
			indices.set(tri++, i3);
		}
	}

	Array arrays;
	arrays.resize(Mesh::ARRAY_MAX);
	arrays[Mesh::ARRAY_VERTEX] = vertices;
	arrays[Mesh::ARRAY_NORMAL] = normals;
	arrays[Mesh::ARRAY_COLOR] = colors;
	arrays[Mesh::ARRAY_INDEX] = indices;

	terrain_mesh.instantiate();
	terrain_mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
	terrain_mesh->surface_set_material(0, terrain_material);

	if (!mesh_instance) {
		mesh_instance = memnew(MeshInstance3D);
		mesh_instance->set_name("TerrainMesh");
		add_child(mesh_instance);
	}
	mesh_instance->set_mesh(terrain_mesh);

	if (generate_collision) {
		Vector<Vector3> faces;
		faces.resize(tri);
		for (int i = 0; i < tri; i++) {
			faces.set(i, vertices[indices[i]]);
		}
		Ref<ConcavePolygonShape3D> shape;
		shape.instantiate();
		shape->set_faces(faces);
		if (!collision_body) {
			collision_body = memnew(StaticBody3D);
			collision_body->set_name("TerrainCollision");
			add_child(collision_body);
			collision_shape_node = memnew(CollisionShape3D);
			collision_shape_node->set_name("TerrainHeightfield");
			collision_body->add_child(collision_shape_node);
		}
		collision_shape_node->set_shape(shape);
		collision_shape_node->set_disabled(false);
	} else if (collision_shape_node) {
		collision_shape_node->set_disabled(true);
	}
}

void JasperTerrain::_mark_changed() {
	if (is_inside_tree()) {
		_rebuild();
	}
}

void JasperTerrain::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_READY: {
			if (!terrain_material.is_valid()) {
				terrain_material.instantiate();
				terrain_material->set_flag(StandardMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
				terrain_material->set_roughness(0.92f);
			}
			if (heights.size() != CLAMP(resolution, 4, 513) * CLAMP(resolution, 4, 513)) {
				_generate_heights();
			}
			_rebuild();
		} break;
		default:
			break;
	}
}

void JasperTerrain::set_terrain_size(const Vector2 &p_size) {
	terrain_size = Vector2(MAX(p_size.x, 1.0f), MAX(p_size.y, 1.0f));
	_mark_changed();
}

Vector2 JasperTerrain::get_terrain_size() const {
	return terrain_size;
}

void JasperTerrain::set_resolution(int p_resolution) {
	int new_res = CLAMP(p_resolution, 4, 513);
	if (new_res == resolution) {
		return;
	}
	resolution = new_res;
	if (is_inside_tree()) {
		_generate_heights();
		_rebuild();
	}
}

int JasperTerrain::get_resolution() const {
	return resolution;
}

void JasperTerrain::set_max_height(float p_height) {
	max_height = MAX(p_height, 0.01f);
	if (heights.size() == CLAMP(resolution, 4, 513) * CLAMP(resolution, 4, 513)) {
		for (int i = 0; i < heights.size(); i++) {
			float normalized = heights[i] / MAX(max_height, 0.0001f);
			heights.set(i, CLAMP(normalized, 0.0f, 1.0f) * max_height);
		}
	}
	_mark_changed();
}

float JasperTerrain::get_max_height() const {
	return max_height;
}

void JasperTerrain::set_seed(int p_seed) {
	if (terrain_seed == p_seed) {
		return;
	}
	terrain_seed = p_seed;
	if (is_inside_tree()) {
		_generate_heights();
		_rebuild();
	}
}

int JasperTerrain::get_seed() const {
	return terrain_seed;
}

void JasperTerrain::set_frequency(float p_frequency) {
	frequency = MAX(p_frequency, 0.0001f);
	if (is_inside_tree()) {
		_generate_heights();
		_rebuild();
	}
}

float JasperTerrain::get_frequency() const {
	return frequency;
}

void JasperTerrain::set_octaves(int p_octaves) {
	octaves = CLAMP(p_octaves, 1, 8);
	if (is_inside_tree()) {
		_generate_heights();
		_rebuild();
	}
}

int JasperTerrain::get_octaves() const {
	return octaves;
}

void JasperTerrain::set_generate_collision(bool p_enabled) {
	generate_collision = p_enabled;
	_mark_changed();
}

bool JasperTerrain::is_generate_collision_enabled() const {
	return generate_collision;
}

void JasperTerrain::set_sand_color(const Color &p_color) {
	sand_color = p_color;
	_mark_changed();
}

Color JasperTerrain::get_sand_color() const {
	return sand_color;
}

void JasperTerrain::set_grass_color(const Color &p_color) {
	grass_color = p_color;
	_mark_changed();
}

Color JasperTerrain::get_grass_color() const {
	return grass_color;
}

void JasperTerrain::set_rock_color(const Color &p_color) {
	rock_color = p_color;
	_mark_changed();
}

Color JasperTerrain::get_rock_color() const {
	return rock_color;
}

void JasperTerrain::set_snow_color(const Color &p_color) {
	snow_color = p_color;
	_mark_changed();
}

Color JasperTerrain::get_snow_color() const {
	return snow_color;
}

void JasperTerrain::set_snow_line(float p_value) {
	snow_line = CLAMP(p_value, 0.0f, 1.0f);
	_mark_changed();
}

float JasperTerrain::get_snow_line() const {
	return snow_line;
}

void JasperTerrain::set_rock_slope(float p_value) {
	rock_slope = CLAMP(p_value, 0.0f, 1.0f);
	_mark_changed();
}

float JasperTerrain::get_rock_slope() const {
	return rock_slope;
}

void JasperTerrain::regenerate() {
	_generate_heights();
	_rebuild();
}

void JasperTerrain::set_height_data(const PackedFloat32Array &p_heights) {
	int n = CLAMP(resolution, 4, 513);
	if (p_heights.size() != n * n) {
		ERR_FAIL_MSG(vformat("Height data size must be %d (resolution * resolution).", n * n));
	}
	heights.resize(p_heights.size());
	for (int i = 0; i < p_heights.size(); i++) {
		heights.set(i, p_heights[i]);
	}
	_mark_changed();
}

PackedFloat32Array JasperTerrain::get_height_data() const {
	PackedFloat32Array result;
	result.resize(heights.size());
	for (int i = 0; i < heights.size(); i++) {
		result.set(i, heights[i]);
	}
	return result;
}

float JasperTerrain::get_height_at(float p_x, float p_z) const {
	int n = CLAMP(resolution, 4, 513);
	if (heights.size() != n * n) {
		return 0.0f;
	}
	float fx = (p_x + terrain_size.x * 0.5f) / terrain_size.x * (float)(n - 1);
	float fz = (p_z + terrain_size.y * 0.5f) / terrain_size.y * (float)(n - 1);
	if (fx < 0.0f || fz < 0.0f || fx > (float)(n - 1) || fz > (float)(n - 1)) {
		return 0.0f;
	}
	int x0 = (int)Math::floor(fx);
	int z0 = (int)Math::floor(fz);
	int x1 = MIN(x0 + 1, n - 1);
	int z1 = MIN(z0 + 1, n - 1);
	float tx = fx - (float)x0;
	float tz = fz - (float)z0;
	float h00 = heights[z0 * n + x0];
	float h10 = heights[z0 * n + x1];
	float h01 = heights[z1 * n + x0];
	float h11 = heights[z1 * n + x1];
	return Math::lerp(Math::lerp(h00, h10, tx), Math::lerp(h01, h11, tx), tz);
}

Vector3 JasperTerrain::get_normal_at(float p_x, float p_z) const {
	float eps_x = terrain_size.x / (float)MAX(CLAMP(resolution, 4, 513) - 1, 1);
	float eps_z = terrain_size.y / (float)MAX(CLAMP(resolution, 4, 513) - 1, 1);
	float h_l = get_height_at(p_x - eps_x, p_z);
	float h_r = get_height_at(p_x + eps_x, p_z);
	float h_d = get_height_at(p_x, p_z - eps_z);
	float h_u = get_height_at(p_x, p_z + eps_z);
	return Vector3(-(h_r - h_l) / (2.0f * eps_x), 1.0f, -(h_u - h_d) / (2.0f * eps_z)).normalized();
}

void JasperTerrain::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_terrain_size", "size"), &JasperTerrain::set_terrain_size);
	ClassDB::bind_method(D_METHOD("get_terrain_size"), &JasperTerrain::get_terrain_size);
	ClassDB::bind_method(D_METHOD("set_resolution", "resolution"), &JasperTerrain::set_resolution);
	ClassDB::bind_method(D_METHOD("get_resolution"), &JasperTerrain::get_resolution);
	ClassDB::bind_method(D_METHOD("set_max_height", "height"), &JasperTerrain::set_max_height);
	ClassDB::bind_method(D_METHOD("get_max_height"), &JasperTerrain::get_max_height);
	ClassDB::bind_method(D_METHOD("set_seed", "seed"), &JasperTerrain::set_seed);
	ClassDB::bind_method(D_METHOD("get_seed"), &JasperTerrain::get_seed);
	ClassDB::bind_method(D_METHOD("set_frequency", "frequency"), &JasperTerrain::set_frequency);
	ClassDB::bind_method(D_METHOD("get_frequency"), &JasperTerrain::get_frequency);
	ClassDB::bind_method(D_METHOD("set_octaves", "octaves"), &JasperTerrain::set_octaves);
	ClassDB::bind_method(D_METHOD("get_octaves"), &JasperTerrain::get_octaves);
	ClassDB::bind_method(D_METHOD("set_generate_collision", "enabled"), &JasperTerrain::set_generate_collision);
	ClassDB::bind_method(D_METHOD("is_generate_collision_enabled"), &JasperTerrain::is_generate_collision_enabled);
	ClassDB::bind_method(D_METHOD("set_sand_color", "color"), &JasperTerrain::set_sand_color);
	ClassDB::bind_method(D_METHOD("get_sand_color"), &JasperTerrain::get_sand_color);
	ClassDB::bind_method(D_METHOD("set_grass_color", "color"), &JasperTerrain::set_grass_color);
	ClassDB::bind_method(D_METHOD("get_grass_color"), &JasperTerrain::get_grass_color);
	ClassDB::bind_method(D_METHOD("set_rock_color", "color"), &JasperTerrain::set_rock_color);
	ClassDB::bind_method(D_METHOD("get_rock_color"), &JasperTerrain::get_rock_color);
	ClassDB::bind_method(D_METHOD("set_snow_color", "color"), &JasperTerrain::set_snow_color);
	ClassDB::bind_method(D_METHOD("get_snow_color"), &JasperTerrain::get_snow_color);
	ClassDB::bind_method(D_METHOD("set_snow_line", "value"), &JasperTerrain::set_snow_line);
	ClassDB::bind_method(D_METHOD("get_snow_line"), &JasperTerrain::get_snow_line);
	ClassDB::bind_method(D_METHOD("set_rock_slope", "value"), &JasperTerrain::set_rock_slope);
	ClassDB::bind_method(D_METHOD("get_rock_slope"), &JasperTerrain::get_rock_slope);
	ClassDB::bind_method(D_METHOD("regenerate"), &JasperTerrain::regenerate);
	ClassDB::bind_method(D_METHOD("set_height_data", "heights"), &JasperTerrain::set_height_data);
	ClassDB::bind_method(D_METHOD("get_height_data"), &JasperTerrain::get_height_data);
	ClassDB::bind_method(D_METHOD("get_height_at", "x", "z"), &JasperTerrain::get_height_at);
	ClassDB::bind_method(D_METHOD("get_normal_at", "x", "z"), &JasperTerrain::get_normal_at);

	ADD_GROUP("Terrain", "terrain_");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "terrain_size", PROPERTY_HINT_NONE, "suffix:m"), "set_terrain_size", "get_terrain_size");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "resolution", PROPERTY_HINT_RANGE, "4,513,1"), "set_resolution", "get_resolution");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_height", PROPERTY_HINT_RANGE, "0.1,2000,0.1,or_greater,suffix:m"), "set_max_height", "get_max_height");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "seed"), "set_seed", "get_seed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "frequency", PROPERTY_HINT_RANGE, "0.0001,2,0.0001"), "set_frequency", "get_frequency");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "octaves", PROPERTY_HINT_RANGE, "1,8,1"), "set_octaves", "get_octaves");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "generate_collision"), "set_generate_collision", "is_generate_collision_enabled");
	ADD_GROUP("Colors", "");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "sand_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_sand_color", "get_sand_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "grass_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_grass_color", "get_grass_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "rock_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_rock_color", "get_rock_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "snow_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_snow_color", "get_snow_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "snow_line", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_snow_line", "get_snow_line");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rock_slope", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_rock_slope", "get_rock_slope");
}

JasperTerrain::JasperTerrain() {
	terrain_material.instantiate();
	terrain_material->set_flag(StandardMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
	terrain_material->set_roughness(0.92f);
}
