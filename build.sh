scons platform=linuxbsd \
     library_type=static_library \
     use_static_cpp=yes \
     execinfo=no \
     use_system_libraries=false \
     CC="$HOME/gd/bin/zig-cc -target x86_64-linux-musl" \
     CXX="$HOME/gd/bin/zig-c++ -target x86_64-linux-musl"

scons platform=linuxbsd target=template_release \
    library_type=static_library \
    use_static_cpp=yes \
    execinfo=no \
    use_system_libraries=false \
    ccflags="-g0" \
    CC="$HOME/gd/bin/zig-cc -target x86_64-linux-musl" \
    CXX="$HOME/gd/bin/zig-c++ -target x86_64-linux-musl"

scons platform=linuxbsd arch=arm64 \
     library_type=static_library \
     use_static_cpp=yes \
     execinfo=no \
     use_system_libraries=false \
     CC="$HOME/gd/bin/zig-cc -target aarch64-linux-musl" \
     CXX="$HOME/gd/bin/zig-c++ -target aarch64-linux-musl"

scons platform=linuxbsd target=template_release arch=arm64 \
    library_type=static_library \
    use_static_cpp=yes \
    execinfo=no \
    use_system_libraries=false \
    ccflags="-g0" \
    CC="$HOME/gd/bin/zig-cc -target aarch64-linux-musl" \
    CXX="$HOME/gd/bin/zig-c++ -target aarch64-linux-musl"

scons platform=web target=template_release

rclone copyto --progress ./bin/libgodot.linuxbsd.editor.x86_64.a r2:graphics-gd/libgodot.musl.editor.amd64.a
rclone copyto --progress ./bin/libgodot.linuxbsd.template_release.x86_64.a r2:graphics-gd/libgodot.musl.amd64.a
rclone copyto --progress ./bin/godot.web.template_release.wasm32.zip r2:graphics-gd/godot.web.template_release.wasm32.zip
rclone copyto --progress ./bin/libgodot.linuxbsd.editor.arm64.a r2:graphics-gd/libgodot.musl.editor.arm64.a
rclone copyto --progress ./bin/libgodot.linuxbsd.template_release.arm64.a r2:graphics-gd/libgodot.musl.arm64.a
