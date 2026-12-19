def can_build(env, platform):
    # Metal ray tracing outside RenderingDevice: Apple Silicon macOS with the Metal driver.
    return platform == "macos"


def configure(env):
    pass


def get_doc_classes():
    return ["MetalRayTracing"]


def get_doc_path():
    return "doc_classes"
