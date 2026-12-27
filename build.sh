# Builds what gd downloads from release.graphics.gd, and uploads it.
#
# The Linux libraries are for glibc 2.17, and gd links them so that they run on
# musl too (hence execinfo=no: musl has none). The libgodot.musl.* that are up
# there are for gd before that, do not delete them.

set -e # so that nothing is uploaded unless all of it was built.

scons platform=linuxbsd \
     library_type=static_library \
     extra_suffix=glibc \
     use_static_cpp=yes \
     execinfo=no \
     use_system_libraries=false \
     ccflags="-g0" \
     CC="$HOME/gd/bin/zig-cc -target x86_64-linux-gnu.2.17" \
     CXX="$HOME/gd/bin/zig-c++ -target x86_64-linux-gnu.2.17"

scons platform=linuxbsd target=template_release \
    library_type=static_library \
    extra_suffix=glibc \
    use_static_cpp=yes \
    execinfo=no \
    use_system_libraries=false \
    ccflags="-g0" \
    CC="$HOME/gd/bin/zig-cc -target x86_64-linux-gnu.2.17" \
    CXX="$HOME/gd/bin/zig-c++ -target x86_64-linux-gnu.2.17"

scons platform=linuxbsd arch=arm64 \
     library_type=static_library \
     extra_suffix=glibc \
     use_static_cpp=yes \
     execinfo=no \
     use_system_libraries=false \
     ccflags="-g0" \
     CC="$HOME/gd/bin/zig-cc -target aarch64-linux-gnu.2.17" \
     CXX="$HOME/gd/bin/zig-c++ -target aarch64-linux-gnu.2.17"

scons platform=linuxbsd target=template_release arch=arm64 \
    library_type=static_library \
    extra_suffix=glibc \
    use_static_cpp=yes \
    execinfo=no \
    use_system_libraries=false \
    ccflags="-g0" \
    CC="$HOME/gd/bin/zig-cc -target aarch64-linux-gnu.2.17" \
    CXX="$HOME/gd/bin/zig-c++ -target aarch64-linux-gnu.2.17"

scons platform=web target=template_release

rclone copyto --progress ./bin/libgodot.linuxbsd.editor.x86_64.glibc.a r2:graphics-gd/libgodot.glibc.editor.amd64.a
rclone copyto --progress ./bin/libgodot.linuxbsd.template_release.x86_64.glibc.a r2:graphics-gd/libgodot.glibc.amd64.a
rclone copyto --progress ./bin/godot.web.template_release.wasm32.zip r2:graphics-gd/godot.web.template_release.wasm32.zip
rclone copyto --progress ./bin/libgodot.linuxbsd.editor.arm64.glibc.a r2:graphics-gd/libgodot.glibc.editor.arm64.a
rclone copyto --progress ./bin/libgodot.linuxbsd.template_release.arm64.glibc.a r2:graphics-gd/libgodot.glibc.arm64.a
