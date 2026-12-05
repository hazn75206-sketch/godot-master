/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/

#include "register_types.h"

#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/object/class_db.h"
#include "core/object/script_language.h"
#include "luau_script.h"
#include "luau_vm.h"

static Ref<ResourceFormatLoaderLuau> resource_loader_luau;
static Ref<ResourceFormatSaverLuau> resource_saver_luau;
extern LuauLanguage *luau_language;

void initialize_luau_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SERVERS) {
		GDREGISTER_CLASS(LuauVM);
		GDREGISTER_CLASS(LuauScript);

		luau_language = memnew(LuauLanguage);
		ScriptServer::register_language(luau_language);

		resource_loader_luau.instantiate();
		ResourceLoader::add_resource_format_loader(resource_loader_luau);
		resource_saver_luau.instantiate();
		ResourceSaver::add_resource_format_saver(resource_saver_luau);
	}
}

void uninitialize_luau_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SERVERS) {
		if (luau_language) {
			ScriptServer::unregister_language(luau_language);
			memdelete(luau_language);
			luau_language = nullptr;
		}
		ResourceLoader::remove_resource_format_loader(resource_loader_luau);
		resource_loader_luau.unref();
		ResourceSaver::remove_resource_format_saver(resource_saver_luau);
		resource_saver_luau.unref();
	}
}
