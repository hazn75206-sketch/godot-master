#pragma once

#include "core/os/mutex.h"
#include "scene/resources/material.h"

class JasperGradientSkyMaterial : public Material {
	GDCLASS(JasperGradientSkyMaterial, Material);

	Color top_color = Color(0.2, 0.45, 0.85);
	Color horizon_color = Color(0.85, 0.9, 0.96);
	Color bottom_color = Color(0.36, 0.34, 0.32);
	float top_exponent = 0.6f;
	float bottom_exponent = 0.4f;
	float horizon_offset = 0.0f;
	float intensity = 1.0f;

	static Mutex shader_mutex;
	static RID shader_cache;

	static void _update_shader();
	RID get_shader_cache() const;

protected:
	static void _bind_methods();

public:
	void set_top_color(const Color &p_color);
	Color get_top_color() const;
	void set_horizon_color(const Color &p_color);
	Color get_horizon_color() const;
	void set_bottom_color(const Color &p_color);
	Color get_bottom_color() const;
	void set_top_exponent(float p_value);
	float get_top_exponent() const;
	void set_bottom_exponent(float p_value);
	float get_bottom_exponent() const;
	void set_horizon_offset(float p_value);
	float get_horizon_offset() const;
	void set_intensity(float p_value);
	float get_intensity() const;

	virtual Shader::Mode get_shader_mode() const override;
	virtual RID get_shader_rid() const override;
	virtual RID get_rid() const override;

	static void cleanup_shader();

	JasperGradientSkyMaterial();
	~JasperGradientSkyMaterial();
};
