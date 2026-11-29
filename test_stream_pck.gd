# Headless test for streaming a remote .pck over HTTP.
#   bin/godot.linuxbsd.editor.x86_64 --headless --script test_stream_pck.gd
# Optionally pass a URL as the first arg; defaults to the live library pack.
extends SceneTree

func _init() -> void:
	var url := "https://vpk.quetzal.community/library.pck"
	var args := OS.get_cmdline_user_args()
	if args.size() > 0:
		url = args[0]

	print("== streaming pack test ==")
	print("URL: ", url)

	var t0 := Time.get_ticks_msec()
	var ok := ProjectSettings.load_resource_pack(url, false)
	print("load_resource_pack -> ", ok, "  (", Time.get_ticks_msec() - t0, " ms)")
	if not ok:
		quit(1)
		return

	# Enumerate a handful of packed files to prove the directory parsed.
	var found: Array[String] = []
	_walk("res://", found, 12)
	print("listed ", found.size(), " packed files (first 12):")
	for p in found:
		print("  ", p)

	# Read one small file fully and one resource load, timing each.
	if found.size() > 0:
		var p := found[0]
		var t1 := Time.get_ticks_msec()
		var f := FileAccess.open(p, FileAccess.READ)
		if f != null:
			var n := f.get_length()
			var data := f.get_buffer(n)
			print("read ", p, " -> ", data.size(), "/", n, " bytes  (", Time.get_ticks_msec() - t1, " ms)")
		else:
			print("FAILED to open ", p)

	print("== done ==")
	quit(0)

func _walk(dir: String, out: Array[String], limit: int) -> void:
	if out.size() >= limit:
		return
	var d := DirAccess.open(dir)
	if d == null:
		return
	d.list_dir_begin()
	var name := d.get_next()
	while name != "":
		var full := dir.path_join(name) if dir != "res://" else "res://" + name
		if d.current_is_dir():
			_walk(full, out, limit)
		else:
			out.append(full)
			if out.size() >= limit:
				break
		name = d.get_next()
	d.list_dir_end()
