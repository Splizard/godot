def can_build(env, platform):
    # The engine that runs a thasm program (thimble.c) is arm64's, of Apple's
    # systems and linux, and is built with its set of gadgets, which is made
    # ahead of the engine (see SCsub).
    import os

    return (
        platform in ("macos", "ios", "linuxbsd")
        and env["arch"] == "arm64"
        and os.path.exists(os.path.join(os.path.dirname(os.path.abspath(__file__)), "thimble_set.S"))
    )


def configure(env):
    pass
