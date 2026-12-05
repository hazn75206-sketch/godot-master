/**************************************************************************/
/*  register_types.h                                                      */
/**************************************************************************/

#pragma once

#include "modules/register_module_types.h"

void initialize_luau_module(ModuleInitializationLevel p_level);
void uninitialize_luau_module(ModuleInitializationLevel p_level);
