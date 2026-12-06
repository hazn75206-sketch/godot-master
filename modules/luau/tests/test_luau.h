/**************************************************************************/
/*  test_luau.h                                                           */
/**************************************************************************/

#pragma once

#include "tests/test_macros.h"

#include "modules/luau/luau_script.h"
#include "modules/luau/luau_vm.h"
#include "scene/2d/node_2d.h"
#include "scene/main/timer.h"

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

TEST_CASE("[Luau] VM calls functions with arguments and returns values") {
    Ref<LuauVM> vm;
    vm.instantiate();
    CHECK(vm.is_valid());
    CHECK(vm->execute_source("function add(a, b) return a + b end") == OK);

    Vector<Variant> args;
    args.push_back(20);
    args.push_back(22);
    Variant result;
    CHECK(vm->call_function_with_args("add", args, &result) == OK);
    CHECK(double(result) == 42.0);
}

TEST_CASE("[Luau] VM converts array-like tables to Array") {
    Ref<LuauVM> vm;
    vm.instantiate();
    CHECK(vm.is_valid());
    CHECK(vm->execute_source("function values() return { 3, 4, 5 } end") == OK);

    Variant result;
    CHECK(vm->call_function_with_args("values", Vector<Variant>(), &result) == OK);
    CHECK(result.get_type() == Variant::ARRAY);
    Array array = result;
    CHECK(array.size() == 3);
    CHECK(int(array[0]) == 3);
    CHECK(int(array[2]) == 5);
}

TEST_CASE("[Luau] VM sandbox hides unsafe libraries") {
    Ref<LuauVM> vm;
    vm.instantiate();
    CHECK(vm.is_valid());
    CHECK(vm->execute_source("assert(os == nil); assert(io == nil); assert(debug == nil)") == OK);
}

TEST_CASE("[Luau] Script discovers methods with the Luau parser") {
    Ref<LuauScript> script;
    script.instantiate();
    script->set_source_code("function _ready() end\nlocal function helper() end\nfunction self:custom_method() end\n");
    CHECK(script->reload() == OK);
    CHECK(script->has_method("_ready"));
    CHECK(script->has_method("helper"));
    CHECK(script->has_method("custom_method"));
}

TEST_CASE("[Luau] Script reads base type annotation") {
    Ref<LuauScript> script;
    script.instantiate();
    script->set_source_code("--!base Node2D\nfunction _ready() end\n");
    CHECK(script->reload() == OK);
    CHECK(script->get_instance_base_type() == StringName("Node2D"));
}

TEST_CASE("[Luau] VM exposes property get/set and method calls") {
    Node2D *node = memnew(Node2D);
    node->set_name("LuauNode");
    node->set_rotation(0.25);
    {
        Ref<LuauVM> vm;
        vm.instantiate();
        vm->bind_node(node);
        CHECK(vm->execute_source("self:set('rotation', 1.5); assert(math.abs(self:get('rotation') - 1.5) < 0.001); assert(self:call('get_name') == 'LuauNode'); self:set('position', Vector2(10, 20)); local p = self:get('position'); assert(p.x == 10 and p.y == 20)") == OK);
    }
    memdelete(node);
}

TEST_CASE("[Luau] VM exposes generic object helpers and constructors") {
    Ref<LuauVM> vm;
    vm.instantiate();
    CHECK(vm->execute_source("local n = create_instance('Node2D'); assert(n ~= nil); assert(n:get_class() == 'Node2D'); assert(n:is_class('Node2D')); assert(n:is_valid()); n:call('free'); local v = Vector3(1, 2, 3); assert(v.z == 3)") == OK);
}

TEST_CASE("[Luau] VM connects Luau callbacks to Godot signals") {
    Timer *timer = memnew(Timer);
    {
        Ref<LuauVM> vm;
        vm.instantiate();
        vm->bind_node(timer);
        CHECK(vm->execute_source("local hits = 0; self:connect('timeout', function() hits += 1 end); self:call('emit_signal', 'timeout'); function get_hits() return hits end") == OK);
        Variant result;
        CHECK(vm->call_function_with_args("get_hits", Vector<Variant>(), &result) == OK);
        CHECK(int(result) == 1);
    }
    memdelete(timer);
}

TEST_CASE("[Luau] VM exposes safe node proxies") {
    Node2D *parent = memnew(Node2D);
    parent->set_name("Parent");
    Node2D *child = memnew(Node2D);
    child->set_name("Child");
    parent->add_child(child);
    {
        Ref<LuauVM> vm;
        vm.instantiate();
        vm->bind_node(parent);
        CHECK(vm->execute_source("local c = self:get_node('Child'); assert(c ~= nil); assert(c:get_name() == 'Child'); assert(self:get_child(0):get_name() == 'Child'); assert(self:get_child_count() == 1); assert(#self:get_children() == 1); assert(c:get_parent():get_name() == 'Parent'); assert(self:get_parent() == nil)") == OK);
    }
    memdelete(parent);
}
} // namespace TestLuau
