#include "skybox_material.h"

#include "core/io/image.h"
#include "core/math/math_funcs.h"
#include "core/object/class_db.h"
#include "core/templates/vector.h"
#include "servers/rendering/rendering_server.h"

#include "resources/Daylight_Box_Back_png.h"
#include "resources/Daylight_Box_Bottom_png.h"
#include "resources/Daylight_Box_Front_png.h"
#include "resources/Daylight_Box_Left_png.h"
#include "resources/Daylight_Box_Right_png.h"
#include "resources/Daylight_Box_Top_png.h"

#include <cstring>

Mutex SkyboxMaterial::shader_mutex;
RID SkyboxMaterial::shader_cache;
Ref<Cubemap> SkyboxMaterial::default_cubemap;

static Ref<Image> _load_png(const unsigned char *p_data, unsigned int p_len) {
	Vector<uint8_t> bytes;
	bytes.resize((int)p_len);
	memcpy(bytes.ptrw(), p_data, p_len);

	Ref<Image> image;
	image.instantiate();
	Error err = image->load_png_from_buffer(bytes);
	ERR_FAIL_COND_V_MSG(err != OK, Ref<Image>(), vformat("SkyboxMaterial: failed to decode a default sky face (error %d).", (int)err));
	return image;
}

Ref<Cubemap> SkyboxMaterial::get_default_cubemap() {
	if (default_cubemap.is_null()) {
		Vector<Ref<Image>> images;
		images.push_back(_load_png(Daylight_Box_Right_png, Daylight_Box_Right_png_len));
		images.push_back(_load_png(Daylight_Box_Left_png, Daylight_Box_Left_png_len));
		images.push_back(_load_png(Daylight_Box_Top_png, Daylight_Box_Top_png_len));
		images.push_back(_load_png(Daylight_Box_Bottom_png, Daylight_Box_Bottom_png_len));
		images.push_back(_load_png(Daylight_Box_Front_png, Daylight_Box_Front_png_len));
		images.push_back(_load_png(Daylight_Box_Back_png, Daylight_Box_Back_png_len));

		Ref<Cubemap> cube;
		cube.instantiate();
		Error err = cube->create_from_images(images);
		ERR_FAIL_COND_V_MSG(err != OK, Ref<Cubemap>(), vformat("SkyboxMaterial: failed to create the default cubemap (error %d).", (int)err));
		default_cubemap = cube;
	}
	return default_cubemap;
}

void SkyboxMaterial::_update_texture_param() {
	Ref<Cubemap> tex = use_default_sky ? get_default_cubemap() : texture;
	if (tex.is_valid() && tex->get_width() > 0 && tex->get_height() > 0 && tex->get_layers() == 6) {
		RS::get_singleton()->material_set_param(_get_material(), "sky_cube", tex->get_rid());
	} else {
		RS::get_singleton()->material_set_param(_get_material(), "sky_cube", Variant());
	}
}

void SkyboxMaterial::set_texture(const Ref<Cubemap> &p_texture) {
	if (p_texture.is_null() || p_texture->get_width() <= 0 || p_texture->get_height() <= 0 || p_texture->get_layers() != 6 || p_texture == get_default_cubemap()) {
		use_default_sky = true;
		texture = Ref<Cubemap>();
	} else {
		use_default_sky = false;
		texture = p_texture;
	}
	_update_texture_param();
	notify_property_list_changed();
}

Ref<Cubemap> SkyboxMaterial::get_texture() const {
	if (use_default_sky) {
		return Ref<Cubemap>();
	}
	return texture;
}

void SkyboxMaterial::set_color(const Color &p_color) {
	color = p_color;
	RS::get_singleton()->material_set_param(_get_material(), "tint", color);
}

Color SkyboxMaterial::get_color() const {
	return color;
}

void SkyboxMaterial::set_rotation(float p_degrees) {
	rotation = p_degrees;
	RS::get_singleton()->material_set_param(_get_material(), "rotation_radians", Math::deg_to_rad(rotation));
}

float SkyboxMaterial::get_rotation() const {
	return rotation;
}

void SkyboxMaterial::set_use_default_sky(bool p_enabled) {
	if (use_default_sky == p_enabled) {
		return;
	}
	use_default_sky = p_enabled;
	if (use_default_sky) {
		texture = Ref<Cubemap>();
	} else if (texture.is_null()) {
		texture = get_default_cubemap();
	}
	_update_texture_param();
	notify_property_list_changed();
}

bool SkyboxMaterial::is_using_default_sky() const {
	return use_default_sky;
}

void SkyboxMaterial::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name == "texture" && use_default_sky) {
		p_property.usage &= ~PROPERTY_USAGE_STORAGE;
	}
}

Shader::Mode SkyboxMaterial::get_shader_mode() const {
	return Shader::MODE_SKY;
}

RID SkyboxMaterial::get_shader_cache() const {
	_update_shader();
	return shader_cache;
}

RID SkyboxMaterial::get_rid() const {
	_update_shader();
	RS::get_singleton()->material_set_shader(_get_material(), shader_cache);
	return _get_material();
}

RID SkyboxMaterial::get_shader_rid() const {
	return get_shader_cache();
}

void SkyboxMaterial::cleanup_shader() {
	MutexLock lock(shader_mutex);
	if (shader_cache.is_valid()) {
		RS::get_singleton()->free_rid(shader_cache);
		shader_cache = RID();
	}
	default_cubemap = Ref<Cubemap>();
}

void SkyboxMaterial::_update_shader() {
	MutexLock lock(shader_mutex);
	if (shader_cache.is_valid()) {
		return;
	}

	shader_cache = RS::get_singleton()->shader_create();
	RS::get_singleton()->shader_set_code(shader_cache, R"SHADER(
shader_type sky;
render_mode use_debanding;

uniform samplerCube sky_cube : filter_linear, source_color, hint_default_black;
uniform vec4 tint : source_color = vec4(1.0, 1.0, 1.0, 1.0);
uniform float rotation_radians = 0.0;

void sky() {
	vec3 dir = normalize(EYEDIR);
	float c = cos(rotation_radians);
	float s = sin(rotation_radians);
	vec3 rotated = vec3(c * dir.x + s * dir.z, dir.y, -s * dir.x + c * dir.z);
	vec3 color = texture(sky_cube, rotated).rgb * tint.rgb;

	if (LIGHT0_ENABLED) {
		vec3 sun_dir = normalize(LIGHT0_DIRECTION);
		float sun_dot = dot(dir, sun_dir);
		float radius = max(LIGHT0_SIZE * 0.5, radians(0.8));
		float inner = radius * 0.85;
		float above = smoothstep(0.0, 0.06, dir.y);
		float disc = smoothstep(cos(radius), cos(inner), sun_dot) * above;
		float halo = pow(max(sun_dot, 0.0), 32.0) * 0.6 * above;
		vec3 sun_color = LIGHT0_COLOR * LIGHT0_ENERGY;
		color += sun_color * (disc * 6.0 + halo);
	}

	COLOR = color;
}
)SHADER");
}

void SkyboxMaterial::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_texture", "texture"), &SkyboxMaterial::set_texture);
	ClassDB::bind_method(D_METHOD("get_texture"), &SkyboxMaterial::get_texture);
	ClassDB::bind_method(D_METHOD("set_color", "color"), &SkyboxMaterial::set_color);
	ClassDB::bind_method(D_METHOD("get_color"), &SkyboxMaterial::get_color);
	ClassDB::bind_method(D_METHOD("set_rotation", "degrees"), &SkyboxMaterial::set_rotation);
	ClassDB::bind_method(D_METHOD("get_rotation"), &SkyboxMaterial::get_rotation);
	ClassDB::bind_method(D_METHOD("set_use_default_sky", "enabled"), &SkyboxMaterial::set_use_default_sky);
	ClassDB::bind_method(D_METHOD("is_using_default_sky"), &SkyboxMaterial::is_using_default_sky);

	ADD_GROUP("Sky", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_default_sky"), "set_use_default_sky", "is_using_default_sky");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "texture", PROPERTY_HINT_RESOURCE_TYPE, Cubemap::get_class_static(), PROPERTY_USAGE_DEFAULT), "set_texture", "get_texture");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "color"), "set_color", "get_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rotation", PROPERTY_HINT_RANGE, "-360,360,0.1,or_less,or_greater,degrees"), "set_rotation", "get_rotation");
}

SkyboxMaterial::SkyboxMaterial() {
	_set_material(RS::get_singleton()->material_create());
	use_default_sky = true;
	set_color(Color(1.0, 1.0, 1.0, 1.0));
	set_rotation(0.0f);
	_update_texture_param();
}

SkyboxMaterial::~SkyboxMaterial() {
}
