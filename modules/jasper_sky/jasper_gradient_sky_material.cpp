#include "jasper_gradient_sky_material.h"

#include "core/object/class_db.h"
#include "servers/rendering/rendering_server.h"

Mutex JasperGradientSkyMaterial::shader_mutex;
RID JasperGradientSkyMaterial::shader_cache;

void JasperGradientSkyMaterial::set_top_color(const Color &p_color) {
	top_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "top_color", top_color);
}

Color JasperGradientSkyMaterial::get_top_color() const {
	return top_color;
}

void JasperGradientSkyMaterial::set_horizon_color(const Color &p_color) {
	horizon_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "horizon_color", horizon_color);
}

Color JasperGradientSkyMaterial::get_horizon_color() const {
	return horizon_color;
}

void JasperGradientSkyMaterial::set_bottom_color(const Color &p_color) {
	bottom_color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "bottom_color", bottom_color);
}

Color JasperGradientSkyMaterial::get_bottom_color() const {
	return bottom_color;
}

void JasperGradientSkyMaterial::set_top_exponent(float p_value) {
	top_exponent = CLAMP(p_value, 0.05f, 8.0f);
	RS::get_singleton()->material_set_param(_get_material(), "top_exponent", top_exponent);
}

float JasperGradientSkyMaterial::get_top_exponent() const {
	return top_exponent;
}

void JasperGradientSkyMaterial::set_bottom_exponent(float p_value) {
	bottom_exponent = CLAMP(p_value, 0.05f, 8.0f);
	RS::get_singleton()->material_set_param(_get_material(), "bottom_exponent", bottom_exponent);
}

float JasperGradientSkyMaterial::get_bottom_exponent() const {
	return bottom_exponent;
}

void JasperGradientSkyMaterial::set_horizon_offset(float p_value) {
	horizon_offset = CLAMP(p_value, -1.0f, 1.0f);
	RS::get_singleton()->material_set_param(_get_material(), "horizon_offset", horizon_offset);
}

float JasperGradientSkyMaterial::get_horizon_offset() const {
	return horizon_offset;
}

void JasperGradientSkyMaterial::set_intensity(float p_value) {
	intensity = MAX(p_value, 0.0f);
	RS::get_singleton()->material_set_param(_get_material(), "intensity", intensity);
}

float JasperGradientSkyMaterial::get_intensity() const {
	return intensity;
}

Shader::Mode JasperGradientSkyMaterial::get_shader_mode() const {
	return Shader::MODE_SKY;
}

RID JasperGradientSkyMaterial::get_shader_cache() const {
	_update_shader();
	return shader_cache;
}

RID JasperGradientSkyMaterial::get_rid() const {
	_update_shader();
	RS::get_singleton()->material_set_shader(_get_material(), shader_cache);
	return _get_material();
}

RID JasperGradientSkyMaterial::get_shader_rid() const {
	return get_shader_cache();
}

void JasperGradientSkyMaterial::cleanup_shader() {
	MutexLock lock(shader_mutex);
	if (shader_cache.is_valid()) {
		RS::get_singleton()->free_rid(shader_cache);
		shader_cache = RID();
	}
}

void JasperGradientSkyMaterial::_update_shader() {
	MutexLock lock(shader_mutex);
	if (shader_cache.is_valid()) {
		return;
	}

	shader_cache = RS::get_singleton()->shader_create();
	RS::get_singleton()->shader_set_code(shader_cache, R"SHADER(
shader_type sky;
render_mode use_debanding;

uniform vec4 top_color : source_color = vec4(0.2, 0.45, 0.85, 1.0);
uniform vec4 horizon_color : source_color = vec4(0.85, 0.9, 0.96, 1.0);
uniform vec4 bottom_color : source_color = vec4(0.36, 0.34, 0.32, 1.0);
uniform float top_exponent : hint_range(0.05, 8.0) = 0.6;
uniform float bottom_exponent : hint_range(0.05, 8.0) = 0.4;
uniform float horizon_offset : hint_range(-1.0, 1.0) = 0.0;
uniform float intensity : hint_range(0.0, 4.0) = 1.0;

void sky() {
	float height = normalize(EYEDIR).y - horizon_offset;
	float top = pow(clamp(height / max(1.0 - horizon_offset, 0.0001), 0.0, 1.0), top_exponent);
	float bottom = pow(clamp(-height / max(1.0 + horizon_offset, 0.0001), 0.0, 1.0), bottom_exponent);
	vec3 horizon = horizon_color.rgb;
	vec3 color = horizon + (top_color.rgb - horizon) * top + (bottom_color.rgb - horizon) * bottom;
	COLOR = color * intensity;
}
)SHADER");
}

void JasperGradientSkyMaterial::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_top_color", "color"), &JasperGradientSkyMaterial::set_top_color);
	ClassDB::bind_method(D_METHOD("get_top_color"), &JasperGradientSkyMaterial::get_top_color);
	ClassDB::bind_method(D_METHOD("set_horizon_color", "color"), &JasperGradientSkyMaterial::set_horizon_color);
	ClassDB::bind_method(D_METHOD("get_horizon_color"), &JasperGradientSkyMaterial::get_horizon_color);
	ClassDB::bind_method(D_METHOD("set_bottom_color", "color"), &JasperGradientSkyMaterial::set_bottom_color);
	ClassDB::bind_method(D_METHOD("get_bottom_color"), &JasperGradientSkyMaterial::get_bottom_color);
	ClassDB::bind_method(D_METHOD("set_top_exponent", "value"), &JasperGradientSkyMaterial::set_top_exponent);
	ClassDB::bind_method(D_METHOD("get_top_exponent"), &JasperGradientSkyMaterial::get_top_exponent);
	ClassDB::bind_method(D_METHOD("set_bottom_exponent", "value"), &JasperGradientSkyMaterial::set_bottom_exponent);
	ClassDB::bind_method(D_METHOD("get_bottom_exponent"), &JasperGradientSkyMaterial::get_bottom_exponent);
	ClassDB::bind_method(D_METHOD("set_horizon_offset", "value"), &JasperGradientSkyMaterial::set_horizon_offset);
	ClassDB::bind_method(D_METHOD("get_horizon_offset"), &JasperGradientSkyMaterial::get_horizon_offset);
	ClassDB::bind_method(D_METHOD("set_intensity", "value"), &JasperGradientSkyMaterial::set_intensity);
	ClassDB::bind_method(D_METHOD("get_intensity"), &JasperGradientSkyMaterial::get_intensity);

	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "top_color"), "set_top_color", "get_top_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "horizon_color"), "set_horizon_color", "get_horizon_color");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "bottom_color"), "set_bottom_color", "get_bottom_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "top_exponent", PROPERTY_HINT_RANGE, "0.05,8,0.01"), "set_top_exponent", "get_top_exponent");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bottom_exponent", PROPERTY_HINT_RANGE, "0.05,8,0.01"), "set_bottom_exponent", "get_bottom_exponent");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "horizon_offset", PROPERTY_HINT_RANGE, "-1,1,0.01"), "set_horizon_offset", "get_horizon_offset");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "intensity", PROPERTY_HINT_RANGE, "0,4,0.01"), "set_intensity", "get_intensity");
}

JasperGradientSkyMaterial::JasperGradientSkyMaterial() {
	_set_material(RS::get_singleton()->material_create());
	set_top_color(Color(0.2, 0.45, 0.85));
	set_horizon_color(Color(0.85, 0.9, 0.96));
	set_bottom_color(Color(0.36, 0.34, 0.32));
	set_top_exponent(0.6f);
	set_bottom_exponent(0.4f);
	set_horizon_offset(0.0f);
	set_intensity(1.0f);
}

JasperGradientSkyMaterial::~JasperGradientSkyMaterial() {
}
