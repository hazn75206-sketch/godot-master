#pragma once

#include "core/math/vector3.h"
#include "scene/main/node.h"
#include "scene/resources/environment.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"
#include "scene/resources/sky.h"

class WorldEnvironment;
class JasperSkyboxMaterial;

class Skybox : public Node {
	GDCLASS(Skybox, Node);

	bool sky_visible = true;
	bool use_default_sky = true;
	Ref<Cubemap> texture;
	Color color = Color(1.0, 1.0, 1.0, 1.0);
	float rotation = 0.0f;
	Ref<Material> sky_material;

	Ref<Sky> sky;
	Ref<JasperSkyboxMaterial> default_material;

	WorldEnvironment *world_environment = nullptr;
	bool owns_world_environment = false;
	Ref<Environment> active_environment;
	Ref<Environment> previous_environment;
	bool had_previous_environment = false;
	int previous_bg_mode = 0;
	Color previous_bg_color;
	Ref<Sky> previous_sky;
	int previous_ambient_source = 0;
	float previous_ambient_sky_contribution = 1.0f;
	int previous_reflection_source = 0;
	Vector3 previous_sky_rotation;

	void _setup_sky();
	void _cleanup_sky();
	void _apply_sky();
	void _on_sky_material_changed();

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;
	void _notification(int p_what);

public:
	void set_visible(bool p_visible);
	bool get_visible() const;
	void set_use_default_sky(bool p_enabled);
	bool is_using_default_sky() const;
	void set_texture(const Ref<Cubemap> &p_texture);
	Ref<Cubemap> get_texture() const;
	void set_color(const Color &p_color);
	Color get_color() const;
	void set_rotation(float p_degrees);
	float get_rotation() const;
	void set_sky_material(const Ref<Material> &p_material);
	Ref<Material> get_sky_material() const;
	void apply_default_sky();

	Skybox();
	~Skybox();
};
