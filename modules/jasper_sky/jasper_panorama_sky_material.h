#pragma once

#include "core/os/mutex.h"
#include "scene/resources/material.h"
#include "scene/resources/texture.h"

class JasperPanoramaSkyMaterial : public Material {
	GDCLASS(JasperPanoramaSkyMaterial, Material);

	Ref<Texture2D> panorama;
	Color tint = Color(1.0, 1.0, 1.0, 1.0);
	float exposure = 1.0f;
	float rotation = 0.0f;

	static Mutex shader_mutex;
	static RID shader_cache;

	static void _update_shader();
	RID get_shader_cache() const;

protected:
	static void _bind_methods();

public:
	void set_panorama(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_panorama() const;
	void set_tint(const Color &p_color);
	Color get_tint() const;
	void set_exposure(float p_value);
	float get_exposure() const;
	void set_rotation(float p_degrees);
	float get_rotation() const;

	virtual Shader::Mode get_shader_mode() const override;
	virtual RID get_shader_rid() const override;
	virtual RID get_rid() const override;

	static void cleanup_shader();

	JasperPanoramaSkyMaterial();
	~JasperPanoramaSkyMaterial();
};
