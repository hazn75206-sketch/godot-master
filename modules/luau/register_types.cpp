/**************************************************************************/
/*  register_types.cpp                                                    */
/**************************************************************************/

#include "register_types.h"

#include "core/object/class_db.h"
#include "luau_vm.h"

void initialize_luau_module(ModuleInitializationLevel p_level) {
    if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
        ClassDB::register_class<LuauVM>();
    }
}

void uninitialize_luau_module(ModuleInitializationLevel p_level) {
    (void)p_level;
}
