#include "skybox.h"

#include "core/math/math_funcs.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/message_queue.h"
#include "jasper_skybox_material.h"
#include "scene/3d/world_environment.h"
#include "scene/main/scene_tree.h"
#include "scene/main/viewport.h"
#include "scene/resources/3d/world_3d.h"

void Skybox::_setup_sky() {
	if (!is_inside_tree() || world_environment) {
		return;
	}
	Viewport *viewport = get_viewport();
	SceneTree *tree = get_tree();
	if (!viewport || !tree) {
		return;
	}
	Ref<World3D> world = viewport->find_world_3d();
	if (world.is_null()) {
		return;
	}

	StringName group = "_world_environment_" + itos(world->get_scenario().get_id());
	WorldEnvironment *existing = Object::cast_to<WorldEnvironment>(tree->get_first_node_in_group(group));
	if (existing) {
		world_environment = existing;
		owns_world_environment = false;
		previous_environment = existing->get_environment();
		had_previous_environment = previous_environment.is_valid();
		if (had_previous_environment) {
			active_environment = previous_environment;
			Environment *env = active_environment.ptr();
			previous_bg_mode = env->get_background();
			previous_bg_color = env->get_bg_color();
			previous_sky = env->get_sky();
			previous_ambient_source = env->get_ambient_source();
			previous_ambient_sky_contribution = env->get_ambient_light_sky_contribution();
			previous_reflection_source = env->get_reflection_source();
			previous_sky_rotation = env->get_sky_rotation();
		} else {
			active_environment.instantiate();
			existing->set_environment(active_environment);
		}
	} else {
		active_environment.instantiate();
		world_environment = memnew(WorldEnvironment);
		world_environment->set_environment(active_environment);
		add_child(world_environment, false, INTERNAL_MODE_BACK);
		owns_world_environment = true;
	}

	sky.instantiate();
	_apply_sky();
}

void Skybox::_cleanup_sky() {
	if (sky_material.is_valid()) {
		Callable cb = callable_mp(this, &Skybox::_on_sky_material_changed);
		if (sky_material->is_connected(SNAME("changed"), cb)) {
			sky_material->disconnect(SNAME("changed"), cb);
		}
	}

	if (world_environment) {
		if (owns_world_environment) {
			WorldEnvironment *we = world_environment;
			Node *parent = we->get_parent();
			if (parent) {
				parent->remove_child(we);
			}
			we->queue_free();
		} else if (had_previous_environment && active_environment.is_valid()) {
			Environment *env = active_environment.ptr();
			env->set_background((Environment::BGMode)previous_bg_mode);
			env->set_bg_color(previous_bg_color);
			env->set_sky(previous_sky);
			env->set_ambient_source((Environment::AmbientSource)previous_ambient_source);
			env->set_ambient_light_sky_contribution(previous_ambient_sky_contribution);
			env->set_reflection_source((Environment::ReflectionSource)previous_reflection_source);
			env->set_sky_rotation(previous_sky_rotation);
		} else {
			world_environment->set_environment(Ref<Environment>());
		}
	}

	world_environment = nullptr;
	owns_world_environment = false;
	had_previous_environment = false;
	active_environment = Ref<Environment>();
	previous_environment = Ref<Environment>();
	previous_sky = Ref<Sky>();
	sky = Ref<Sky>();
	default_material = Ref<JasperSkyboxMaterial>();
}

void Skybox::_apply_sky() {
	if (!world_environment || active_environment.is_null()) {
		return;
	}
	if (sky.is_null()) {
		sky.instantiate();
	}

	Ref<Material> material = sky_material;
	if (material.is_null()) {
		if (default_material.is_null()) {
			default_material.instantiate();
		}
		default_material->set_use_default_sky(use_default_sky);
		default_material->set_texture(get_texture());
		default_material->set_color(color);
		default_material->set_rotation(0.0f);
		material = default_material;
	}

	sky->set_material(material);

	Environment *env = active_environment.ptr();
	env->set_sky(sky);
	env->set_sky_rotation(Vector3(0.0f, Math::deg_to_rad(rotation), 0.0f));
	if (sky_visible) {
		env->set_background(Environment::BG_SKY);
	} else {
		env->set_background(Environment::BG_COLOR);
		env->set_bg_color(Color(0.0f, 0.0f, 0.0f));
	}
	env->set_ambient_source(Environment::AMBIENT_SOURCE_SKY);
	env->set_ambient_light_sky_contribution(1.0f);
	env->set_reflection_source(Environment::REFLECTION_SOURCE_SKY);
}

void Skybox::_on_sky_material_changed() {
	_apply_sky();
}

void Skybox::set_visible(bool p_visible) {
	if (sky_visible == p_visible) {
		return;
	}
	sky_visible = p_visible;
	_apply_sky();
}

bool Skybox::get_visible() const {
	return sky_visible;
}

void Skybox::set_use_default_sky(bool p_enabled) {
	if (use_default_sky == p_enabled) {
		return;
	}
	use_default_sky = p_enabled;
	if (use_default_sky) {
		texture = Ref<Cubemap>();
	} else if (texture.is_null()) {
		texture = JasperSkyboxMaterial::get_default_cubemap();
	}
	_apply_sky();
	notify_property_list_changed();
}

bool Skybox::is_using_default_sky() const {
	return use_default_sky;
}

void Skybox::set_texture(const Ref<Cubemap> &p_texture) {
	if (p_texture.is_null() || p_texture == JasperSkyboxMaterial::get_default_cubemap()) {
		use_default_sky = true;
		texture = Ref<Cubemap>();
	} else {
		use_default_sky = false;
		texture = p_texture;
	}
	_apply_sky();
	notify_property_list_changed();
}

Ref<Cubemap> Skybox::get_texture() const {
	if (use_default_sky) {
		return JasperSkyboxMaterial::get_default_cubemap();
	}
	return texture;
}

void Skybox::set_color(const Color &p_color) {
	if (color == p_color) {
		return;
	}
	color = p_color;
	_apply_sky();
}

Color Skybox::get_color() const {
	return color;
}

void Skybox::set_rotation(float p_degrees) {
	if (rotation == p_degrees) {
		return;
	}
	rotation = p_degrees;
	_apply_sky();
}

float Skybox::get_rotation() const {
	return rotation;
}

void Skybox::set_sky_material(const Ref<Material> &p_material) {
	if (sky_material == p_material) {
		return;
	}
	if (sky_material.is_valid()) {
		Callable cb = callable_mp(this, &Skybox::_on_sky_material_changed);
		if (sky_material->is_connected(SNAME("changed"), cb)) {
			sky_material->disconnect(SNAME("changed"), cb);
		}
	}
	sky_material = p_material;
	if (sky_material.is_valid()) {
		sky_material->connect(SNAME("changed"), callable_mp(this, &Skybox::_on_sky_material_changed));
	}
	_apply_sky();
}

Ref<Material> Skybox::get_sky_material() const {
	return sky_material;
}

void Skybox::apply_default_sky() {
	use_default_sky = true;
	texture = Ref<Cubemap>();
	_apply_sky();
	notify_property_list_changed();
}

void Skybox::_validate_property(PropertyInfo &p_property) const {
	if (p_property.name == "texture" && use_default_sky) {
		p_property.usage &= ~PROPERTY_USAGE_STORAGE;
	}
}

void Skybox::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			MessageQueue::get_singleton()->push_callable(callable_mp(this, &Skybox::_setup_sky));
		} break;
		case NOTIFICATION_EXIT_TREE: {
			_cleanup_sky();
		} break;
	}
}

void Skybox::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_visible", "visible"), &Skybox::set_visible);
	ClassDB::bind_method(D_METHOD("get_visible"), &Skybox::get_visible);
	ClassDB::bind_method(D_METHOD("set_use_default_sky", "enabled"), &Skybox::set_use_default_sky);
	ClassDB::bind_method(D_METHOD("is_using_default_sky"), &Skybox::is_using_default_sky);
	ClassDB::bind_method(D_METHOD("set_texture", "texture"), &Skybox::set_texture);
	ClassDB::bind_method(D_METHOD("get_texture"), &Skybox::get_texture);
	ClassDB::bind_method(D_METHOD("set_color", "color"), &Skybox::set_color);
	ClassDB::bind_method(D_METHOD("get_color"), &Skybox::get_color);
	ClassDB::bind_method(D_METHOD("set_rotation", "degrees"), &Skybox::set_rotation);
	ClassDB::bind_method(D_METHOD("get_rotation"), &Skybox::get_rotation);
	ClassDB::bind_method(D_METHOD("set_sky_material", "material"), &Skybox::set_sky_material);
	ClassDB::bind_method(D_METHOD("get_sky_material"), &Skybox::get_sky_material);
	ClassDB::bind_method(D_METHOD("apply_default_sky"), &Skybox::apply_default_sky);

	ADD_GROUP("Skybox", "");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "visible"), "set_visible", "get_visible");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_default_sky"), "set_use_default_sky", "is_using_default_sky");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "texture", PROPERTY_HINT_RESOURCE_TYPE, Cubemap::get_class_static(), PROPERTY_USAGE_DEFAULT | PROPERTY_USAGE_EDITOR_INSTANTIATE_OBJECT), "set_texture", "get_texture");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "color"), "set_color", "get_color");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "rotation", PROPERTY_HINT_RANGE, "-360,360,0.1,or_less,or_greater,degrees"), "set_rotation", "get_rotation");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "sky_material", PROPERTY_HINT_RESOURCE_TYPE, "Material"), "set_sky_material", "get_sky_material");
}

Skybox::Skybox() {
}

Skybox::~Skybox() {
	_cleanup_sky();
}
