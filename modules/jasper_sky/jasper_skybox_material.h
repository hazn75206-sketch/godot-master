#pragma once

#include "core/os/mutex.h"
#include "scene/resources/image_texture.h"
#include "scene/resources/material.h"

class JasperSkyboxMaterial : public Material {
	GDCLASS(JasperSkyboxMaterial, Material);

	Ref<Cubemap> texture;
	Color color = Color(1.0, 1.0, 1.0, 1.0);
	float rotation = 0.0f;
	bool use_default_sky = true;

	static Mutex shader_mutex;
	static RID shader_cache;
	static Ref<Cubemap> default_cubemap;

	static void _update_shader();
	RID get_shader_cache() const;
	void _update_texture_param();

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	void set_texture(const Ref<Cubemap> &p_texture);
	Ref<Cubemap> get_texture() const;
	void set_color(const Color &p_color);
	Color get_color() const;
	void set_rotation(float p_degrees);
	float get_rotation() const;
	void set_use_default_sky(bool p_enabled);
	bool is_using_default_sky() const;

	static Ref<Cubemap> get_default_cubemap();
	static void cleanup_shader();

	virtual Shader::Mode get_shader_mode() const override;
	virtual RID get_shader_rid() const override;
	virtual RID get_rid() const override;

	JasperSkyboxMaterial();
	~JasperSkyboxMaterial();
};
