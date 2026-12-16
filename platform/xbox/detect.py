def get_name():
    return "Xbox"


def can_build():
    # The engine for the Xbox Series consoles is the one for Windows, built with
    # `platform=windows xbox=yes`: what is here is the editor's exporter.
    return False


def get_opts():
    return []


def get_doc_classes():
    return [
        "EditorExportPlatformXbox",
    ]


def get_doc_path():
    return "doc_classes"


def get_flags():
    return {}


def configure(env):
    pass
