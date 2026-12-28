def can_build(env, platform):
    # Editor-only tools; never shipped in export templates.
    return env["target"] not in ("template_release", "template_debug")


def configure(env):
    pass
