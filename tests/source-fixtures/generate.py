"""Generate a staged
fixture for café."""

@fixture
def generate(path):
    return f"{path}/meson.build"
