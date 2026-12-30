#include "panorama_sky_material.h"

#include "core/object/class_db.h"
#include "servers/rendering/rendering_server.h"

Mutex SkyPanoramaMaterial::shader_mutex;
RID SkyPanoramaMaterial::shader_cache;

void SkyPanoramaMaterial::set_panorama(const Ref<Texture2D> &p_texture) {
	panorama = p_texture;
	if (panorama.is_valid()) {
		RS::get_singleton()->material_set_param(_get_material(), "panorama", panorama->get_rid());
	} else {
		RS::get_singleton()->material_set_param(_get_material(), "panorama", Variant());
	}
}

Ref<Texture2D> SkyPanoramaMaterial::get_panorama() const {
	return panorama;
}

void SkyPanoramaMaterial::set_tint(const Color &p_color) {
	tint = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "tint", tint);
}

Color SkyPanoramaMaterial::get_tint() const {
	return tint;
}

void SkyPanoramaMaterial::set_exposure(float p_value) {
	exposure = CLAMP(p_value, 0.0f, 8.0f);
	RS::get_singleton()->material_set_param(_get_material(), "exposure", exposure);
}

float SkyPanoramaMaterial::get_exposure() const {
	return exposure;
}

void SkyPanoramaMaterial::set_rotation(float p_degrees) {
	rotation = p_degrees;
	RS::get_singleton()->material_set_param(_get_material(), "rotation", rotation);
}

float SkyPanoramaMaterial::get_rotation() const {
	return rotation;
}

Shader::Mode SkyPanoramaMaterial::get_shader_mode() const {
	return Shader::MODE_SKY;
}

RID SkyPanoramaMaterial::get_shader_cache() const {
	_update_shader();
	return shader_cache;
}

RID SkyPanoramaMaterial::get_rid() const {
	_update_shader();
	RS::get_singleton()->material_set_shader(_get_material(), shader_cache);
	return _get_material();
}

RID SkyPanoramaMaterial::get_shader_rid() const {
	return get_shader_cache();
}

void SkyPanoramaMaterial::cleanup_shader() {
	MutexLock lock(shader_mutex);
	if (shader_cache.is_valid()) {
		RS::get_singleton()->free_rid(shader_cache);
		shader_cache = RID();
	}
}

void SkyPanoramaMaterial::_update_shader() {
	MutexLock lock(shader_mutex);
	if (shader_cache.is_valid()) {
		return;
	}

	shader_cache = RS::get_singleton()->shader_create();
	RS::get_singleton()->shader_set_code(shader_cache, R"SHADER(
shader_type sky;
render_mode use_debanding;

uniform sampler2D panorama : filter_linear, source_color, repeat_enable, hint_default_black;
uniform vec4 tint : source_color = vec4(1.0, 1.0, 1.0, 1.0);
uniform float exposure = 1.0;
uniform float rotation = 0.0;

void sky() {
	vec2 uv = vec2(fract(SKY_COORDS.x - rotation / 360.0), SKY_COORDS.y);
	vec3 color = texture(panorama, uv).rgb;
	COLOR = color * tint.rgb * exposure;
}
)SHADER");
}

void SkyPanoramaMaterial::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_panorama", "texture"), &SkyPanoramaMaterial::set_panorama);
	ClassDB::bind_method(D_METHOD("get_panorama"), &SkyPanoramaMaterial::get_panorama);
	ClassDB::bind_method(D_METHOD("set_tint", "color"), &SkyPanoramaMaterial::set_tint);
	ClassDB::bind_method(D_METHOD("get_tint"), &SkyPanoramaMaterial::get_tint);
	ClassDB::bind_method(D_METHOD("set_exposure", "value"), &SkyPanoramaMaterial::set_exposure);
	ClassDB::bind_method(D_METHOD("get_exposure"), &SkyPanoramaMaterial::get_exposure);
	ClassDB::bind_method(D_METHOD("set_rotation", "degrees"), &SkyPanoramaMaterial::set_rotation);
	ClassDB::bind_method(D_METHOD("get_rotation"), &SkyPanoramaMaterial::get_rotation);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "panorama", PROPERTY_HINT_RESOURCE_TYPE, Texture2D::get_class_static()), "set_panorama", "get_panorama");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "tint"), "set_tint", "get_tint");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "exposure", PROPERTY_HINT_RANGE, "0,8,0.01"), "set_exposure", "get_exposure");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rotation", PROPERTY_HINT_RANGE, "0,360,0.1,or_less,or_greater,degrees"), "set_rotation", "get_rotation");
}

SkyPanoramaMaterial::SkyPanoramaMaterial() {
	_set_material(RS::get_singleton()->material_create());
	set_tint(Color(1.0, 1.0, 1.0, 1.0));
	set_exposure(1.0f);
	set_rotation(0.0f);
}

SkyPanoramaMaterial::~SkyPanoramaMaterial() {
}
