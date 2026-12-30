#include "register_types.h"

#include "core/object/class_db.h"
#include "jasper_terrain.h"

void initialize_jasper_terrain_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(JasperTerrain);
	}
}

void uninitialize_jasper_terrain_module(ModuleInitializationLevel p_level) {
}
