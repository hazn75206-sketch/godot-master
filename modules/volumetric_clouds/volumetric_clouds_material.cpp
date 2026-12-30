#include "volumetric_clouds_material.h"

#include "core/object/class_db.h"
#include "servers/rendering/rendering_server.h"

Mutex VolumetricCloudsMaterial::shader_mutex;
RID VolumetricCloudsMaterial::shader_cache;

void VolumetricCloudsMaterial::set_sky_top_color(const Color &p_color) {
	sky_top_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "sky_top_color", sky_top_color);
}

Color VolumetricCloudsMaterial::get_sky_top_color() const {
	return sky_top_color;
}

void VolumetricCloudsMaterial::set_sky_horizon_color(const Color &p_color) {
	sky_horizon_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "sky_horizon_color", sky_horizon_color);
}

Color VolumetricCloudsMaterial::get_sky_horizon_color() const {
	return sky_horizon_color;
}

void VolumetricCloudsMaterial::set_ground_color(const Color &p_color) {
	ground_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "ground_color", ground_color);
}

Color VolumetricCloudsMaterial::get_ground_color() const {
	return ground_color;
}

void VolumetricCloudsMaterial::set_cloud_color(const Color &p_color) {
	cloud_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "cloud_color", cloud_color);
}

Color VolumetricCloudsMaterial::get_cloud_color() const {
	return cloud_color;
}

void VolumetricCloudsMaterial::set_cloud_shadow_color(const Color &p_color) {
	cloud_shadow_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "cloud_shadow_color", cloud_shadow_color);
}

Color VolumetricCloudsMaterial::get_cloud_shadow_color() const {
	return cloud_shadow_color;
}

void VolumetricCloudsMaterial::set_coverage(float p_value) {
	coverage = CLAMP(p_value, 0.0f, 1.0f);
	RS::get_singleton()->material_set_param(_get_material(), "coverage", coverage);
}

float VolumetricCloudsMaterial::get_coverage() const {
	return coverage;
}

void VolumetricCloudsMaterial::set_density(float p_value) {
	density = MAX(p_value, 0.0f);
	RS::get_singleton()->material_set_param(_get_material(), "density", density);
}

float VolumetricCloudsMaterial::get_density() const {
	return density;
}

void VolumetricCloudsMaterial::set_cloud_scale(float p_value) {
	cloud_scale = MAX(p_value, 0.1f);
	RS::get_singleton()->material_set_param(_get_material(), "cloud_scale", cloud_scale);
}

float VolumetricCloudsMaterial::get_cloud_scale() const {
	return cloud_scale;
}

void VolumetricCloudsMaterial::set_cloud_height(float p_value) {
	cloud_height = MAX(p_value, 1.0f);
	RS::get_singleton()->material_set_param(_get_material(), "cloud_height", cloud_height);
}

float VolumetricCloudsMaterial::get_cloud_height() const {
	return cloud_height;
}

void VolumetricCloudsMaterial::set_cloud_thickness(float p_value) {
	cloud_thickness = MAX(p_value, 1.0f);
	RS::get_singleton()->material_set_param(_get_material(), "cloud_thickness", cloud_thickness);
}

float VolumetricCloudsMaterial::get_cloud_thickness() const {
	return cloud_thickness;
}

void VolumetricCloudsMaterial::set_cloud_speed(float p_value) {
	cloud_speed = MAX(p_value, 0.0f);
	RS::get_singleton()->material_set_param(_get_material(), "cloud_speed", cloud_speed);
}

float VolumetricCloudsMaterial::get_cloud_speed() const {
	return cloud_speed;
}

void VolumetricCloudsMaterial::set_steps(float p_value) {
	steps = CLAMP(p_value, 4.0f, 48.0f);
	RS::get_singleton()->material_set_param(_get_material(), "steps", steps);
}

float VolumetricCloudsMaterial::get_steps() const {
	return steps;
}

Shader::Mode VolumetricCloudsMaterial::get_shader_mode() const {
	return Shader::MODE_SKY;
}

RID VolumetricCloudsMaterial::get_shader_cache() const {
	_update_shader();
	return shader_cache;
}

RID VolumetricCloudsMaterial::get_rid() const {
	_update_shader();
	RS::get_singleton()->material_set_shader(_get_material(), shader_cache);
	return _get_material();
}

RID VolumetricCloudsMaterial::get_shader_rid() const {
	return get_shader_cache();
}

void VolumetricCloudsMaterial::cleanup_shader() {
	MutexLock lock(shader_mutex);
	if (shader_cache.is_valid()) {
		RS::get_singleton()->free_rid(shader_cache);
		shader_cache = RID();
	}
}

void VolumetricCloudsMaterial::_update_shader() {
	MutexLock lock(shader_mutex);
	if (shader_cache.is_valid()) {
		return;
	}

	shader_cache = RS::get_singleton()->shader_create();
	RS::get_singleton()->shader_set_code(shader_cache, R"SHADER(
shader_type sky;
render_mode use_debanding;

uniform vec4 sky_top_color : source_color = vec4(0.16, 0.37, 0.72, 1.0);
uniform vec4 sky_horizon_color : source_color = vec4(0.62, 0.76, 0.90, 1.0);
uniform vec4 ground_color : source_color = vec4(0.20, 0.18, 0.16, 1.0);
uniform vec4 cloud_color : source_color = vec4(1.0, 1.0, 1.0, 1.0);
uniform vec4 cloud_shadow_color : source_color = vec4(0.45, 0.52, 0.64, 1.0);
uniform float coverage : hint_range(0.0, 1.0) = 0.5;
uniform float density : hint_range(0.0, 4.0) = 1.0;
uniform float cloud_scale : hint_range(0.1, 100.0) = 7.0;
uniform float cloud_height : hint_range(10.0, 10000.0) = 900.0;
uniform float cloud_thickness : hint_range(10.0, 10000.0) = 1400.0;
uniform float cloud_speed : hint_range(0.0, 1.0) = 0.02;
uniform float steps : hint_range(4.0, 48.0) = 16.0;

float hash31(vec3 p) {
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

float value_noise(vec3 p) {
	vec3 i = floor(p);
	vec3 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	float n000 = hash31(i);
	float n100 = hash31(i + vec3(1.0, 0.0, 0.0));
	float n010 = hash31(i + vec3(0.0, 1.0, 0.0));
	float n110 = hash31(i + vec3(1.0, 1.0, 0.0));
	float n001 = hash31(i + vec3(0.0, 0.0, 1.0));
	float n101 = hash31(i + vec3(1.0, 0.0, 1.0));
	float n011 = hash31(i + vec3(0.0, 1.0, 1.0));
	float n111 = hash31(i + vec3(1.0, 1.0, 1.0));
	float x00 = mix(n000, n100, f.x);
	float x10 = mix(n010, n110, f.x);
	float x01 = mix(n001, n101, f.x);
	float x11 = mix(n011, n111, f.x);
	return mix(mix(x00, x10, f.y), mix(x01, x11, f.y), f.z);
}

float cloud_fbm(vec3 p) {
	float value = 0.0;
	float amplitude = 0.5;
	for (int i = 0; i < 4; i++) {
		value += amplitude * value_noise(p);
		p = p * 2.03 + vec3(7.1, 3.7, 5.3);
		amplitude *= 0.5;
	}
	return value;
}

void sky() {
	vec3 dir = normalize(EYEDIR);

	vec3 base = mix(sky_horizon_color.rgb, sky_top_color.rgb, clamp(dir.y, 0.0, 1.0));
	base = mix(ground_color.rgb, base, smoothstep(-0.10, 0.03, dir.y));

	vec3 sun_color = vec3(1.0, 0.93, 0.80);
	if (LIGHT0_ENABLED) {
		sun_color = LIGHT0_COLOR * LIGHT0_ENERGY;
		float sun_dot = dot(LIGHT0_DIRECTION, dir);
		float sun_size = cos(LIGHT0_SIZE);
		float solar_disc = smoothstep(sun_size, sun_size + 0.0008, sun_dot);
		float solar_halo = pow(clamp(sun_dot, 0.0, 1.0), 128.0) * 0.35;
		base += sun_color * (solar_disc * 2.5 + solar_halo);
	}

	float transmittance = 1.0;
	vec3 scattered = vec3(0.0);

	if (dir.y > 0.015 && steps > 0.5) {
		float top = cloud_height + cloud_thickness;
		float t0 = max((cloud_height - POSITION.y) / dir.y, 0.0);
		float t1 = (top - POSITION.y) / dir.y;
		if (POSITION.y > top) {
			t1 = t0;
		}
		t1 = min(t1, t0 + 24000.0);

		if (t1 > t0) {
			float dt = (t1 - t0) / steps;
			vec3 wind = vec3(TIME * cloud_speed * 18.0, 0.0, TIME * cloud_speed * 7.0);
			float threshold = mix(1.02, 0.16, coverage);
			float scale = max(cloud_scale * 180.0, 1.0);
			vec3 p = POSITION + dir * (t0 + dt * 0.5);

			for (int i = 0; i < 48; i++) {
				if (float(i) >= steps) {
					break;
				}
				vec3 sample_pos = (p + wind) / scale;
				float n = cloud_fbm(sample_pos);
				float vertical = clamp((p.y - cloud_height) / cloud_thickness, 0.0, 1.0);
				float profile = smoothstep(0.0, 0.12, vertical) * smoothstep(1.0, 0.60, vertical);
				float shape = smoothstep(threshold, threshold + 0.24, n);
				float dens = shape * profile * density;
				if (dens > 0.001) {
					float light_amount = clamp(n * 1.55 - vertical * 0.65 + 0.35, 0.0, 1.0);
					vec3 ambient = sky_top_color.rgb * 0.38 + sky_horizon_color.rgb * 0.22;
					vec3 lit = mix(cloud_shadow_color.rgb, cloud_color.rgb, light_amount);
					lit *= ambient * 1.15 + sun_color * (0.18 * light_amount + 0.06);
					float alpha = 1.0 - exp(-dens * dt * 0.012);
					scattered += transmittance * alpha * lit;
					transmittance *= 1.0 - alpha;
					if (transmittance < 0.02) {
						break;
					}
				}
				p += dir * dt;
			}
		}
	}

	COLOR = base * transmittance + scattered;
	ALPHA = 1.0;
}
)SHADER");
}

void VolumetricCloudsMaterial::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_sky_top_color", "color"), &VolumetricCloudsMaterial::set_sky_top_color);
	ClassDB::bind_method(D_METHOD("get_sky_top_color"), &VolumetricCloudsMaterial::get_sky_top_color);
	ClassDB::bind_method(D_METHOD("set_sky_horizon_color", "color"), &VolumetricCloudsMaterial::set_sky_horizon_color);
	ClassDB::bind_method(D_METHOD("get_sky_horizon_color"), &VolumetricCloudsMaterial::get_sky_horizon_color);
	ClassDB::bind_method(D_METHOD("set_ground_color", "color"), &VolumetricCloudsMaterial::set_ground_color);
	ClassDB::bind_method(D_METHOD("get_ground_color"), &VolumetricCloudsMaterial::get_ground_color);
	ClassDB::bind_method(D_METHOD("set_cloud_color", "color"), &VolumetricCloudsMaterial::set_cloud_color);
	ClassDB::bind_method(D_METHOD("get_cloud_color"), &VolumetricCloudsMaterial::get_cloud_color);
	ClassDB::bind_method(D_METHOD("set_cloud_shadow_color", "color"), &VolumetricCloudsMaterial::set_cloud_shadow_color);
	ClassDB::bind_method(D_METHOD("get_cloud_shadow_color"), &VolumetricCloudsMaterial::get_cloud_shadow_color);
	ClassDB::bind_method(D_METHOD("set_coverage", "value"), &VolumetricCloudsMaterial::set_coverage);
	ClassDB::bind_method(D_METHOD("get_coverage"), &VolumetricCloudsMaterial::get_coverage);
	ClassDB::bind_method(D_METHOD("set_density", "value"), &VolumetricCloudsMaterial::set_density);
	ClassDB::bind_method(D_METHOD("get_density"), &VolumetricCloudsMaterial::get_density);
	ClassDB::bind_method(D_METHOD("set_cloud_scale", "value"), &VolumetricCloudsMaterial::set_cloud_scale);
	ClassDB::bind_method(D_METHOD("get_cloud_scale"), &VolumetricCloudsMaterial::get_cloud_scale);
	ClassDB::bind_method(D_METHOD("set_cloud_height", "value"), &VolumetricCloudsMaterial::set_cloud_height);
	ClassDB::bind_method(D_METHOD("get_cloud_height"), &VolumetricCloudsMaterial::get_cloud_height);
	ClassDB::bind_method(D_METHOD("set_cloud_thickness", "value"), &VolumetricCloudsMaterial::set_cloud_thickness);
	ClassDB::bind_method(D_METHOD("get_cloud_thickness"), &VolumetricCloudsMaterial::get_cloud_thickness);
	ClassDB::bind_method(D_METHOD("set_cloud_speed", "value"), &VolumetricCloudsMaterial::set_cloud_speed);
	ClassDB::bind_method(D_METHOD("get_cloud_speed"), &VolumetricCloudsMaterial::get_cloud_speed);
	ClassDB::bind_method(D_METHOD("set_steps", "value"), &VolumetricCloudsMaterial::set_steps);
	ClassDB::bind_method(D_METHOD("get_steps"), &VolumetricCloudsMaterial::get_steps);

	ADD_GROUP("Sky", "sky_");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "sky_top_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_sky_top_color", "get_sky_top_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "sky_horizon_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_sky_horizon_color", "get_sky_horizon_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "ground_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_ground_color", "get_ground_color");
	ADD_GROUP("Clouds", "cloud_");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "cloud_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_cloud_color", "get_cloud_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "cloud_shadow_color", PROPERTY_HINT_COLOR_NO_ALPHA), "set_cloud_shadow_color", "get_cloud_shadow_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_coverage", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_coverage", "get_coverage");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_density", PROPERTY_HINT_RANGE, "0,4,0.01"), "set_density", "get_density");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_scale", PROPERTY_HINT_RANGE, "0.1,100,0.1"), "set_cloud_scale", "get_cloud_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_height", PROPERTY_HINT_RANGE, "10,10000,1"), "set_cloud_height", "get_cloud_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_thickness", PROPERTY_HINT_RANGE, "10,10000,1"), "set_cloud_thickness", "get_cloud_thickness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_speed", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_cloud_speed", "get_cloud_speed");
	ADD_GROUP("Quality", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "steps", PROPERTY_HINT_RANGE, "4,48,1"), "set_steps", "get_steps");
}

VolumetricCloudsMaterial::VolumetricCloudsMaterial() {
	_set_material(RS::get_singleton()->material_create());
	set_sky_top_color(Color(0.16, 0.37, 0.72));
	set_sky_horizon_color(Color(0.62, 0.76, 0.90));
	set_ground_color(Color(0.20, 0.18, 0.16));
	set_cloud_color(Color(1.0, 1.0, 1.0));
	set_cloud_shadow_color(Color(0.45, 0.52, 0.64));
	set_coverage(0.5f);
	set_density(1.0f);
	set_cloud_scale(7.0f);
	set_cloud_height(900.0f);
	set_cloud_thickness(1400.0f);
	set_cloud_speed(0.02f);
	set_steps(16.0f);
}

VolumetricCloudsMaterial::~VolumetricCloudsMaterial() {
}
