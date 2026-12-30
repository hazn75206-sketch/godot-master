#pragma once

#include "core/math/vector4.h"
#include "core/os/mutex.h"
#include "scene/resources/material.h"
#include "scene/resources/texture.h"

class JasperProceduralSkyMaterial : public Material {
	GDCLASS(JasperProceduralSkyMaterial, Material);

	Color sky_color = Color(0.24, 0.47, 0.86);
	Color horizon_color = Color(0.8, 0.87, 0.95);
	Color ground_color = Color(0.37, 0.35, 0.33);
	float sky_exponent = 0.5f;
	float ground_blend = 0.06f;
	float sun_size = 1.6f;
	float sun_sharpness = 0.85f;
	float sun_intensity = 6.0f;
	float halo_intensity = 0.6f;
	float halo_exponent = 32.0f;
	float exposure = 1.0f;

	bool clouds_enabled = false;
	Ref<Texture2D> cloud_texture;
	Color cloud_color = Color(1.0, 1.0, 1.0, 1.0);
	float cloud_coverage = 0.5f;
	float cloud_softness = 0.3f;
	float cloud_scale = 0.35f;
	Vector4 cloud_speed = Vector4(0.01f, 0.004f, -0.006f, 0.009f);

	static Mutex shader_mutex;
	static RID shader_cache;

	static void _update_shader();
	RID get_shader_cache() const;
	void _update_clouds_enabled();

protected:
	static void _bind_methods();

public:
	void set_sky_color(const Color &p_color);
	Color get_sky_color() const;
	void set_horizon_color(const Color &p_color);
	Color get_horizon_color() const;
	void set_ground_color(const Color &p_color);
	Color get_ground_color() const;
	void set_sky_exponent(float p_value);
	float get_sky_exponent() const;
	void set_ground_blend(float p_value);
	float get_ground_blend() const;
	void set_sun_size(float p_value);
	float get_sun_size() const;
	void set_sun_sharpness(float p_value);
	float get_sun_sharpness() const;
	void set_sun_intensity(float p_value);
	float get_sun_intensity() const;
	void set_halo_intensity(float p_value);
	float get_halo_intensity() const;
	void set_halo_exponent(float p_value);
	float get_halo_exponent() const;
	void set_exposure(float p_value);
	float get_exposure() const;
	void set_clouds_enabled(bool p_enabled);
	bool is_clouds_enabled() const;
	void set_cloud_texture(const Ref<Texture2D> &p_texture);
	Ref<Texture2D> get_cloud_texture() const;
	void set_cloud_color(const Color &p_color);
	Color get_cloud_color() const;
	void set_cloud_coverage(float p_value);
	float get_cloud_coverage() const;
	void set_cloud_softness(float p_value);
	float get_cloud_softness() const;
	void set_cloud_scale(float p_value);
	float get_cloud_scale() const;
	void set_cloud_speed(const Vector4 &p_speed);
	Vector4 get_cloud_speed() const;

	virtual Shader::Mode get_shader_mode() const override;
	virtual RID get_shader_rid() const override;
	virtual RID get_rid() const override;

	static void cleanup_shader();

	JasperProceduralSkyMaterial();
	~JasperProceduralSkyMaterial();
};
