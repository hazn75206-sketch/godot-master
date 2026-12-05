def can_build(env, platform):
    # Luau's VM requires C++11; its compiler and AST libraries require C++17.
    # Godot's current toolchains satisfy this on supported desktop/Android builds.
    return True


def configure(env):
    pass


def get_doc_classes():
    return []


def get_doc_path():
    return ""
