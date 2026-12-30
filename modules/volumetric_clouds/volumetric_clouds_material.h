#pragma once

#include "core/os/mutex.h"
#include "scene/resources/material.h"

class VolumetricCloudsMaterial : public Material {
	GDCLASS(VolumetricCloudsMaterial, Material);

	Color sky_top_color;
	Color sky_horizon_color;
	Color ground_color;
	Color cloud_color;
	Color cloud_shadow_color;

	float coverage = 0.5f;
	float density = 1.0f;
	float cloud_scale = 7.0f;
	float cloud_height = 900.0f;
	float cloud_thickness = 1400.0f;
	float cloud_speed = 0.02f;
	float steps = 16.0f;

	static Mutex shader_mutex;
	static RID shader_cache;

	static void _update_shader();
	RID get_shader_cache() const;

protected:
	static void _bind_methods();

public:
	void set_sky_top_color(const Color &p_color);
	Color get_sky_top_color() const;
	void set_sky_horizon_color(const Color &p_color);
	Color get_sky_horizon_color() const;
	void set_ground_color(const Color &p_color);
	Color get_ground_color() const;
	void set_cloud_color(const Color &p_color);
	Color get_cloud_color() const;
	void set_cloud_shadow_color(const Color &p_color);
	Color get_cloud_shadow_color() const;

	void set_coverage(float p_value);
	float get_coverage() const;
	void set_density(float p_value);
	float get_density() const;
	void set_cloud_scale(float p_value);
	float get_cloud_scale() const;
	void set_cloud_height(float p_value);
	float get_cloud_height() const;
	void set_cloud_thickness(float p_value);
	float get_cloud_thickness() const;
	void set_cloud_speed(float p_value);
	float get_cloud_speed() const;
	void set_steps(float p_value);
	float get_steps() const;

	virtual Shader::Mode get_shader_mode() const override;
	virtual RID get_shader_rid() const override;
	virtual RID get_rid() const override;

	static void cleanup_shader();

	VolumetricCloudsMaterial();
	~VolumetricCloudsMaterial();
};
