/**************************************************************************/
/*  test_luau.h                                                           */
/**************************************************************************/

#pragma once

#include "tests/test_macros.h"

#include "modules/luau/luau_vm.h"

namespace TestLuau {
TEST_CASE("[Luau] VM executes a simple source chunk") {
    Ref<LuauVM> vm;
    vm.instantiate();
    CHECK(vm.is_valid());
    CHECK(vm->execute_source("local value: number = 40 + 2; assert(value == 42)") == OK);
    CHECK(vm->get_last_error().is_empty());
}

TEST_CASE("[Luau] VM reports runtime errors") {
    Ref<LuauVM> vm;
    vm.instantiate();
    CHECK(vm.is_valid());
    CHECK(vm->execute_source("error('expected test error')") == ERR_SCRIPT_FAILED);
    CHECK_FALSE(vm->get_last_error().is_empty());
}
} // namespace TestLuau
