#include "procedural_sky_material.h"

#include "core/object/class_db.h"
#include "servers/rendering/rendering_server.h"

Mutex SkyProceduralMaterial::shader_mutex;
RID SkyProceduralMaterial::shader_cache;

void SkyProceduralMaterial::set_sky_color(const Color &p_color) {
	sky_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "sky_color", sky_color);
}

Color SkyProceduralMaterial::get_sky_color() const {
	return sky_color;
}

void SkyProceduralMaterial::set_horizon_color(const Color &p_color) {
	horizon_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "horizon_color", horizon_color);
}

Color SkyProceduralMaterial::get_horizon_color() const {
	return horizon_color;
}

void SkyProceduralMaterial::set_ground_color(const Color &p_color) {
	ground_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "ground_color", ground_color);
}

Color SkyProceduralMaterial::get_ground_color() const {
	return ground_color;
}

void SkyProceduralMaterial::set_sky_exponent(float p_value) {
	sky_exponent = CLAMP(p_value, 0.05f, 8.0f);
	RS::get_singleton()->material_set_param(_get_material(), "sky_exponent", sky_exponent);
}

float SkyProceduralMaterial::get_sky_exponent() const {
	return sky_exponent;
}

void SkyProceduralMaterial::set_ground_blend(float p_value) {
	ground_blend = CLAMP(p_value, 0.001f, 1.0f);
	RS::get_singleton()->material_set_param(_get_material(), "ground_blend", ground_blend);
}

float SkyProceduralMaterial::get_ground_blend() const {
	return ground_blend;
}

void SkyProceduralMaterial::set_sun_size(float p_value) {
	sun_size = CLAMP(p_value, 0.05f, 10.0f);
	RS::get_singleton()->material_set_param(_get_material(), "sun_size", sun_size);
}

float SkyProceduralMaterial::get_sun_size() const {
	return sun_size;
}

void SkyProceduralMaterial::set_sun_sharpness(float p_value) {
	sun_sharpness = CLAMP(p_value, 0.0f, 1.0f);
	RS::get_singleton()->material_set_param(_get_material(), "sun_sharpness", sun_sharpness);
}

float SkyProceduralMaterial::get_sun_sharpness() const {
	return sun_sharpness;
}

void SkyProceduralMaterial::set_sun_intensity(float p_value) {
	sun_intensity = CLAMP(p_value, 0.0f, 20.0f);
	RS::get_singleton()->material_set_param(_get_material(), "sun_intensity", sun_intensity);
}

float SkyProceduralMaterial::get_sun_intensity() const {
	return sun_intensity;
}

void SkyProceduralMaterial::set_halo_intensity(float p_value) {
	halo_intensity = CLAMP(p_value, 0.0f, 4.0f);
	RS::get_singleton()->material_set_param(_get_material(), "halo_intensity", halo_intensity);
}

float SkyProceduralMaterial::get_halo_intensity() const {
	return halo_intensity;
}

void SkyProceduralMaterial::set_halo_exponent(float p_value) {
	halo_exponent = CLAMP(p_value, 1.0f, 1024.0f);
	RS::get_singleton()->material_set_param(_get_material(), "halo_exponent", halo_exponent);
}

float SkyProceduralMaterial::get_halo_exponent() const {
	return halo_exponent;
}

void SkyProceduralMaterial::set_exposure(float p_value) {
	exposure = CLAMP(p_value, 0.0f, 8.0f);
	RS::get_singleton()->material_set_param(_get_material(), "exposure", exposure);
}

float SkyProceduralMaterial::get_exposure() const {
	return exposure;
}

void SkyProceduralMaterial::_update_clouds_enabled() {
	RS::get_singleton()->material_set_param(_get_material(), "clouds_enabled", clouds_enabled ? 1.0f : 0.0f);
}

void SkyProceduralMaterial::set_clouds_enabled(bool p_enabled) {
	clouds_enabled = p_enabled;
	_update_clouds_enabled();
}

bool SkyProceduralMaterial::is_clouds_enabled() const {
	return clouds_enabled;
}

void SkyProceduralMaterial::set_cloud_texture(const Ref<Texture2D> &p_texture) {
	cloud_texture = p_texture;
	if (cloud_texture.is_valid()) {
		RS::get_singleton()->material_set_param(_get_material(), "cloud_texture", cloud_texture->get_rid());
	} else {
		RS::get_singleton()->material_set_param(_get_material(), "cloud_texture", Variant());
	}
}

Ref<Texture2D> SkyProceduralMaterial::get_cloud_texture() const {
	return cloud_texture;
}

void SkyProceduralMaterial::set_cloud_color(const Color &p_color) {
	cloud_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "cloud_color", cloud_color);
}

Color SkyProceduralMaterial::get_cloud_color() const {
	return cloud_color;
}

void SkyProceduralMaterial::set_cloud_coverage(float p_value) {
	cloud_coverage = CLAMP(p_value, 0.0f, 1.0f);
	RS::get_singleton()->material_set_param(_get_material(), "cloud_coverage", cloud_coverage);
}

float SkyProceduralMaterial::get_cloud_coverage() const {
	return cloud_coverage;
}

void SkyProceduralMaterial::set_cloud_softness(float p_value) {
	cloud_softness = CLAMP(p_value, 0.01f, 1.0f);
	RS::get_singleton()->material_set_param(_get_material(), "cloud_softness", cloud_softness);
}

float SkyProceduralMaterial::get_cloud_softness() const {
	return cloud_softness;
}

void SkyProceduralMaterial::set_cloud_scale(float p_value) {
	cloud_scale = MAX(p_value, 0.0f);
	RS::get_singleton()->material_set_param(_get_material(), "cloud_scale", cloud_scale);
}

float SkyProceduralMaterial::get_cloud_scale() const {
	return cloud_scale;
}

void SkyProceduralMaterial::set_cloud_speed(const Vector4 &p_speed) {
	cloud_speed = p_speed;
	RS::get_singleton()->material_set_param(_get_material(), "cloud_speed", cloud_speed);
}

Vector4 SkyProceduralMaterial::get_cloud_speed() const {
	return cloud_speed;
}

Shader::Mode SkyProceduralMaterial::get_shader_mode() const {
	return Shader::MODE_SKY;
}

RID SkyProceduralMaterial::get_shader_cache() const {
	_update_shader();
	return shader_cache;
}

RID SkyProceduralMaterial::get_rid() const {
	_update_shader();
	RS::get_singleton()->material_set_shader(_get_material(), shader_cache);
	return _get_material();
}

RID SkyProceduralMaterial::get_shader_rid() const {
	return get_shader_cache();
}

void SkyProceduralMaterial::cleanup_shader() {
	MutexLock lock(shader_mutex);
	if (shader_cache.is_valid()) {
		RS::get_singleton()->free_rid(shader_cache);
		shader_cache = RID();
	}
}

void SkyProceduralMaterial::_update_shader() {
	MutexLock lock(shader_mutex);
	if (shader_cache.is_valid()) {
		return;
	}

	shader_cache = RS::get_singleton()->shader_create();
	RS::get_singleton()->shader_set_code(shader_cache, R"SHADER(
shader_type sky;
render_mode use_debanding;

uniform vec4 sky_color : source_color = vec4(0.24, 0.47, 0.86, 1.0);
uniform vec4 horizon_color : source_color = vec4(0.8, 0.87, 0.95, 1.0);
uniform vec4 ground_color : source_color = vec4(0.37, 0.35, 0.33, 1.0);
uniform float sky_exponent : hint_range(0.05, 8.0) = 0.5;
uniform float ground_blend : hint_range(0.001, 1.0) = 0.06;
uniform float sun_size : hint_range(0.05, 10.0) = 1.6;
uniform float sun_sharpness : hint_range(0.0, 1.0) = 0.85;
uniform float sun_intensity : hint_range(0.0, 20.0) = 6.0;
uniform float halo_intensity : hint_range(0.0, 4.0) = 0.6;
uniform float halo_exponent : hint_range(1.0, 1024.0) = 32.0;
uniform float exposure : hint_range(0.0, 8.0) = 1.0;

uniform float clouds_enabled = 0.0;
uniform sampler2D cloud_texture : filter_linear, repeat_enable, hint_default_black;
uniform vec4 cloud_color : source_color = vec4(1.0, 1.0, 1.0, 1.0);
uniform float cloud_coverage : hint_range(0.0, 1.0) = 0.5;
uniform float cloud_softness : hint_range(0.01, 1.0) = 0.3;
uniform float cloud_scale : hint_range(0.0, 10.0) = 0.35;
uniform vec4 cloud_speed = vec4(0.01, 0.004, -0.006, 0.009);

void sky() {
	vec3 direction = normalize(EYEDIR);
	float height = direction.y;
	float sky_amount = pow(clamp(height, 0.0, 1.0), sky_exponent);
	float ground_amount = smoothstep(0.0, ground_blend, -height);
	vec3 color = mix(horizon_color.rgb, sky_color.rgb, sky_amount);
	color = mix(color, ground_color.rgb, ground_amount);

	vec3 sun_color = vec3(0.0);
	float has_sun = 0.0;
	if (LIGHT0_ENABLED) {
		sun_color = LIGHT0_COLOR * LIGHT0_ENERGY;
		has_sun = 1.0;
	}
	float cos_angle = dot(direction, LIGHT0_DIRECTION);
	float above = 1.0 - ground_amount;
	float halo = pow(max(cos_angle, 0.0), halo_exponent) * halo_intensity;
	color += sun_color * has_sun * halo * mix(0.35, 1.0, above);

	float outer = radians(sun_size);
	float inner = outer * min(sun_sharpness, 0.995);
	float disc = smoothstep(cos(outer), cos(inner), cos_angle) * above;

	if (clouds_enabled > 0.5) {
		vec2 plane = direction.xz / (max(height, 0.0) + 0.2) * cloud_scale;
		vec2 offset1 = fract(cloud_speed.xy * TIME);
		vec2 offset2 = fract(cloud_speed.zw * TIME);
		float layer1 = texture(cloud_texture, plane + offset1).r;
		float layer2 = texture(cloud_texture, plane * 2.3 + vec2(0.37, 0.71) + offset2).r;
		float density = layer1 * 0.65 + layer2 * 0.35;
		float threshold = 1.0 - cloud_coverage;
		float cloud = smoothstep(threshold, threshold + cloud_softness, density);
		cloud *= smoothstep(0.02, 0.25, height) * cloud_color.a;
		vec3 cloud_lit = cloud_color.rgb * (mix(horizon_color.rgb, vec3(1.0), 0.6) + sun_color * has_sun * halo * 2.0);
		color = mix(color, cloud_lit, cloud);
		disc *= 1.0 - cloud;
	}

	color += sun_color * has_sun * disc * sun_intensity;
	COLOR = color * exposure;
}
)SHADER");
}

void SkyProceduralMaterial::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_sky_color", "color"), &SkyProceduralMaterial::set_sky_color);
	ClassDB::bind_method(D_METHOD("get_sky_color"), &SkyProceduralMaterial::get_sky_color);
	ClassDB::bind_method(D_METHOD("set_horizon_color", "color"), &SkyProceduralMaterial::set_horizon_color);
	ClassDB::bind_method(D_METHOD("get_horizon_color"), &SkyProceduralMaterial::get_horizon_color);
	ClassDB::bind_method(D_METHOD("set_ground_color", "color"), &SkyProceduralMaterial::set_ground_color);
	ClassDB::bind_method(D_METHOD("get_ground_color"), &SkyProceduralMaterial::get_ground_color);
	ClassDB::bind_method(D_METHOD("set_sky_exponent", "value"), &SkyProceduralMaterial::set_sky_exponent);
	ClassDB::bind_method(D_METHOD("get_sky_exponent"), &SkyProceduralMaterial::get_sky_exponent);
	ClassDB::bind_method(D_METHOD("set_ground_blend", "value"), &SkyProceduralMaterial::set_ground_blend);
	ClassDB::bind_method(D_METHOD("get_ground_blend"), &SkyProceduralMaterial::get_ground_blend);
	ClassDB::bind_method(D_METHOD("set_sun_size", "value"), &SkyProceduralMaterial::set_sun_size);
	ClassDB::bind_method(D_METHOD("get_sun_size"), &SkyProceduralMaterial::get_sun_size);
	ClassDB::bind_method(D_METHOD("set_sun_sharpness", "value"), &SkyProceduralMaterial::set_sun_sharpness);
	ClassDB::bind_method(D_METHOD("get_sun_sharpness"), &SkyProceduralMaterial::get_sun_sharpness);
	ClassDB::bind_method(D_METHOD("set_sun_intensity", "value"), &SkyProceduralMaterial::set_sun_intensity);
	ClassDB::bind_method(D_METHOD("get_sun_intensity"), &SkyProceduralMaterial::get_sun_intensity);
	ClassDB::bind_method(D_METHOD("set_halo_intensity", "value"), &SkyProceduralMaterial::set_halo_intensity);
	ClassDB::bind_method(D_METHOD("get_halo_intensity"), &SkyProceduralMaterial::get_halo_intensity);
	ClassDB::bind_method(D_METHOD("set_halo_exponent", "value"), &SkyProceduralMaterial::set_halo_exponent);
	ClassDB::bind_method(D_METHOD("get_halo_exponent"), &SkyProceduralMaterial::get_halo_exponent);
	ClassDB::bind_method(D_METHOD("set_exposure", "value"), &SkyProceduralMaterial::set_exposure);
	ClassDB::bind_method(D_METHOD("get_exposure"), &SkyProceduralMaterial::get_exposure);
	ClassDB::bind_method(D_METHOD("set_clouds_enabled", "enabled"), &SkyProceduralMaterial::set_clouds_enabled);
	ClassDB::bind_method(D_METHOD("is_clouds_enabled"), &SkyProceduralMaterial::is_clouds_enabled);
	ClassDB::bind_method(D_METHOD("set_cloud_texture", "texture"), &SkyProceduralMaterial::set_cloud_texture);
	ClassDB::bind_method(D_METHOD("get_cloud_texture"), &SkyProceduralMaterial::get_cloud_texture);
	ClassDB::bind_method(D_METHOD("set_cloud_color", "color"), &SkyProceduralMaterial::set_cloud_color);
	ClassDB::bind_method(D_METHOD("get_cloud_color"), &SkyProceduralMaterial::get_cloud_color);
	ClassDB::bind_method(D_METHOD("set_cloud_coverage", "value"), &SkyProceduralMaterial::set_cloud_coverage);
	ClassDB::bind_method(D_METHOD("get_cloud_coverage"), &SkyProceduralMaterial::get_cloud_coverage);
	ClassDB::bind_method(D_METHOD("set_cloud_softness", "value"), &SkyProceduralMaterial::set_cloud_softness);
	ClassDB::bind_method(D_METHOD("get_cloud_softness"), &SkyProceduralMaterial::get_cloud_softness);
	ClassDB::bind_method(D_METHOD("set_cloud_scale", "value"), &SkyProceduralMaterial::set_cloud_scale);
	ClassDB::bind_method(D_METHOD("get_cloud_scale"), &SkyProceduralMaterial::get_cloud_scale);
	ClassDB::bind_method(D_METHOD("set_cloud_speed", "speed"), &SkyProceduralMaterial::set_cloud_speed);
	ClassDB::bind_method(D_METHOD("get_cloud_speed"), &SkyProceduralMaterial::get_cloud_speed);

	ADD_GROUP("Sky", "");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "sky_color"), "set_sky_color", "get_sky_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "horizon_color"), "set_horizon_color", "get_horizon_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "ground_color"), "set_ground_color", "get_ground_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sky_exponent", PROPERTY_HINT_RANGE, "0.05,8,0.01"), "set_sky_exponent", "get_sky_exponent");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ground_blend", PROPERTY_HINT_RANGE, "0.001,1,0.001"), "set_ground_blend", "get_ground_blend");
	ADD_GROUP("Sun", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_size", PROPERTY_HINT_RANGE, "0.05,10,0.01,degrees"), "set_sun_size", "get_sun_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_sharpness", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_sun_sharpness", "get_sun_sharpness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sun_intensity", PROPERTY_HINT_RANGE, "0,20,0.01"), "set_sun_intensity", "get_sun_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "halo_intensity", PROPERTY_HINT_RANGE, "0,4,0.01"), "set_halo_intensity", "get_halo_intensity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "halo_exponent", PROPERTY_HINT_RANGE, "1,1024,1"), "set_halo_exponent", "get_halo_exponent");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "exposure", PROPERTY_HINT_RANGE, "0,8,0.01"), "set_exposure", "get_exposure");
	ADD_GROUP("Clouds", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "clouds_enabled"), "set_clouds_enabled", "is_clouds_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "cloud_texture", PROPERTY_HINT_RESOURCE_TYPE, "Texture2D"), "set_cloud_texture", "get_cloud_texture");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "cloud_color"), "set_cloud_color", "get_cloud_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_coverage", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_cloud_coverage", "get_cloud_coverage");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_softness", PROPERTY_HINT_RANGE, "0.01,1,0.01"), "set_cloud_softness", "get_cloud_softness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cloud_scale", PROPERTY_HINT_RANGE, "0,10,0.01"), "set_cloud_scale", "get_cloud_scale");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR4, "cloud_speed"), "set_cloud_speed", "get_cloud_speed");
}

SkyProceduralMaterial::SkyProceduralMaterial() {
	_set_material(RS::get_singleton()->material_create());
	set_sky_color(Color(0.24, 0.47, 0.86));
	set_horizon_color(Color(0.8, 0.87, 0.95));
	set_ground_color(Color(0.37, 0.35, 0.33));
	set_sky_exponent(0.5f);
	set_ground_blend(0.06f);
	set_sun_size(1.6f);
	set_sun_sharpness(0.85f);
	set_sun_intensity(6.0f);
	set_halo_intensity(0.6f);
	set_halo_exponent(32.0f);
	set_exposure(1.0f);
	set_clouds_enabled(false);
	set_cloud_color(Color(1.0, 1.0, 1.0, 1.0));
	set_cloud_coverage(0.5f);
	set_cloud_softness(0.3f);
	set_cloud_scale(0.35f);
	set_cloud_speed(Vector4(0.01f, 0.004f, -0.006f, 0.009f));
}

SkyProceduralMaterial::~SkyProceduralMaterial() {
}
