# Streaming a .pck over HTTP (incl. Web) — prototype

Status doc / design notes. Started 2026-06-22, autonomous prototype session.

## Goal
Let Godot mount a `.pck` directly from an HTTP(S) URL and read only the bytes
needed on demand (HTTP Range requests), instead of downloading the whole pack
first. Must work on the **web** platform too. Mirrors what aviary already does
on desktop (its Go `httpseek` = an `io.ReadSeeker` over Range requests, fed to
the stock PCK parser).

## Design (engine-native version of aviary's approach)
aviary desktop = `httpseek` (seekable HTTP reader) + stock PCK parser.
Engine equivalent = a new **seekable `FileAccessHTTP`** + the **existing**
`PackedSourcePCK`. Nothing in the pack-parsing path changes.

Key facts found in the engine:
- `PackedSourcePCK::try_open_pack()` opens the backing pack via
  `FileAccess::open(path, READ)` (core/io/file_access_pack.cpp:219).
- Each in-pack file read also goes through a `FileAccessPack` whose backing
  file is `FileAccess::open(pf.pack, READ)`.
- So if `FileAccess::open()` returns a `FileAccessHTTP` for `http(s)://` paths,
  BOTH directory parsing and per-file reads stream transparently over Range.

Therefore the whole feature = one new `FileAccess` backend + a 3-line hook in
`FileAccess::open()`. `add_pack("https://host/x.pck")` then just works:
`ProjectSettings.load_resource_pack("https://host/library.pck")`.

### Transports (the only platform-specific part)
`FileAccess::get_buffer()` is **synchronous**. The byte fetch is abstracted to
`_fetch(start, len)`:
- **Desktop / default:** Godot `HTTPClient` (keep-alive, TLS, redirects),
  blocking poll loop. Cross-platform, lets us test against the real pck now.
- **Web (`WEB_ENABLED`):** a **synchronous `XMLHttpRequest`** with a `Range`
  header (EM_JS). Synchronous XHR is only allowed off the browser main thread,
  so the web template must be built with **`proxy_to_pthread=yes`** (runs the
  engine main loop on a worker). `threads=yes` is already the default.

### Caching
- Per-URL shared state (keyed by URL) so multiple `FileAccessHTTP` instances to
  the same pack share the probe + fetched bytes; guarded by a `Mutex`.
- Block cache: reads aligned to `BLOCK_SIZE` (256 KiB); contiguous missing
  blocks in a request are coalesced into one Range fetch; simple LRU cap.
- (Future) persist blocks to `user://` / IDBFS for cross-session caching, and a
  `Last-Modified`/`ETag` freshness check (aviary currently lacks one).

## Web build constraint summary
- main loop on browser main thread (default) → sync XHR / `Atomics.wait`
  forbidden → **must** use `proxy_to_pthread=yes` so the loop is on a worker.
- Needs cross-origin isolation (COOP/COEP headers) for SharedArrayBuffer
  (already required by `threads=yes`), and the pck host must send
  `Accept-Ranges: bytes` + CORS (`Access-Control-Allow-Origin`,
  `Access-Control-Expose-Headers: Content-Range`).

## Live pack facts (probed 2026-06-22)
- `https://vpk.quetzal.community/library.pck` = 2,343,740,752 bytes (2.34 GB),
  Cloudflare R2. `accept-ranges: bytes`, 206 + `content-range` confirmed, magic
  `GDPC`, PCK format v3 (godot 4.6). Great desktop test target: mount a 2.34 GB
  remote pack, read a small file by fetching only a few hundred KB.
- **No CORS headers** on R2 → browser cross-origin fetch is blocked. Desktop is
  unaffected (no CORS). For a browser end-to-end the pck must be same-origin or
  served with `Access-Control-Allow-Origin` + `Access-Control-Expose-Headers:
  Content-Range, Accept-Ranges`. See tools/serve_web_test.py.

## Results (desktop, validated 2026-06-22)
Built `bin/godot.linuxbsd.editor.x86_64` with the feature; tested over plain
HTTP (a `serve_web_test.py` range server) to isolate the logic from TLS.

CORRECTNESS — `/tmp/webtest/verify.gd` vs a local 1.33 MB pck → **PASS**:
  - mounted via `load_resource_pack("http://…/test.pck")`
  - `res://data/hello.txt` read correctly
  - `big.bin` seek@600000 + partial read byte-exact; full 1.33 MB read checksum clean

EFFICIENCY — read ONE 46-byte file from a **65 MB** pck → **256 KiB fetched (0.388%)**:
      RANGE 0-0           (1 byte)     # probe: length via Content-Range
      RANGE 0-262143      (256 KiB)    # block 0: PCK header + dir start + hello data
      RANGE 67108864-…    (308 bytes)  # tail block: PCK v4 directory
  i.e. only the blocks actually touched are transferred. This is the whole point.

TLS note: in `--headless --script` mode the default CA bundle isn't loaded
(`Crypto::load_default_certificates` runs in Main::start, not in script mode), so
the live https pack errors with "SSL module failed to initialize". A normal
engine/aviary run loads certs and works. (Robustness TODО: poll-loop timeouts +
optional unsafe-TLS fallback for headless tools.)

## Web validation (2026-06-22)
- Built `bin/godot.web.template_release.wasm32.{wasm,js,zip}` WITH the feature —
  `file_access_http.cpp` + the `EM_JS` sync-XHR transport **compile & link for
  wasm** cleanly.
- The exact web byte-transport (sync `XMLHttpRequest` + `Range` +
  `overrideMimeType("…x-user-defined")` byte extraction) was run in **real
  chromium** against a same-origin range server → `STATUS=206`, correct
  `Content-Range`, bytes byte-exact → **PASS**. (It worked on the main thread,
  so `proxy_to_pthread` is NOT strictly required, though it avoids main-thread
  jank during fetches.)
- Full in-engine browser e2e (exported a minimal GDScript project, ran in
  headless chromium with software WebGL2 via llvmpipe + `--ignore-gpu-blocklist`)
  got the engine to load wasm+pck, then hit `ReferenceError: Go is not defined`.
  CAUSE: this fork's `platform/web/js/engine/engine.js` is customized for
  graphics.gd — it does `new Go()` and cross-copies Go↔Godot wasm memory, so the
  web template only boots inside aviary's Go/graphics.gd harness; a standalone
  GDScript export can't run it. The true in-engine web e2e must therefore be
  driven from aviary's Go web build (call `load_resource_pack("https://…")` from
  Go). All constituent parts are validated; this last wiring is aviary-side.

## Progress
- [x] Research aviary streaming + Godot web/pck internals (two deep dives).
- [x] Design + hook point confirmed.
- [x] Implement `FileAccessHTTP` (core/io/file_access_http.{h,cpp}).
- [x] Hook into `FileAccess::open()`.
- [x] Build desktop editor; tested over HTTP — correctness PASS, 0.388% fetched.
- [x] Robustness: connect/request/body wall-clock timeouts (dead host fails in ~240ms).
- [x] Web build (`platform=web target=template_release`) — feature compiles + links.
- [x] Web transport (sync XHR EM_JS) validated in real chromium — PASS.
- [x] Test harness (`tools/serve_web_test.py`) + this doc.
- [blocked-by-env] Full in-engine browser e2e — fork's web template requires the
  graphics.gd Go harness (`new Go()`); must be driven from aviary's Go web build.

## Remaining / next steps (handoff)
1. **In-engine web e2e**: from aviary's Go (graphics.gd) web build, call
   `ProjectSettings.load_resource_pack("https://host/library.pck")` then load a
   `res://library/...` resource. Build that web target with the streaming flag
   set as needed; verify in a browser (COOP/COEP + CORS as above).
2. **CORS on R2**: add CORS to the vpk.quetzal.community bucket (or front it) so
   the browser can range-fetch `library.pck` cross-origin.
3. **Persistent cache (web)**: optionally back the block cache with IDBFS/`user://`
   so revisits skip re-fetching (the cache is currently in-memory, per session).
4. **Freshness**: capture ETag/Last-Modified on probe and revalidate (aviary's
   desktop path currently has no freshness check either).
5. Consider upstreaming `FileAccessHTTP` as a general feature (read-only,
   opt-in via `http(s)://` paths) — it's isolated and reuses PackedSourcePCK.

## Usage
Mount and stream a remote pack exactly like a local one:

    # GDScript
    ProjectSettings.load_resource_pack("https://host/library.pck")
    var f := FileAccess.open("res://library/foo.png", FileAccess.READ)  # streams

Any `FileAccess.open("http(s)://…", READ)` returns a streaming handle, so the
stock PCK parser + `FileAccessPack` reads pull only the touched bytes. Bytes are
cached per-URL in 256 KiB blocks (LRU, ~64 MiB cap) shared across handles.

### Web build
The web byte-fetch is a **synchronous** ranged `XMLHttpRequest`, which browsers
only allow OFF the main thread. So build the web template with the engine loop
on a worker:

    scons platform=web target=template_release proxy_to_pthread=yes
    # threads=yes is already the default and is required.

Runtime requirements for the browser:
  * Cross-origin isolation (for SharedArrayBuffer/threads): serve the page with
        Cross-Origin-Opener-Policy: same-origin
        Cross-Origin-Embedder-Policy: require-corp
  * The pack host must allow ranges + CORS:
        Accept-Ranges: bytes
        Access-Control-Allow-Origin: <origin>            (or *)
        Access-Control-Expose-Headers: Content-Range, Accept-Ranges, Content-Length
  * `tools/serve_web_test.py` sets all of these for local testing.

Without `proxy_to_pthread=yes` the feature compiles but the sync XHR throws at
runtime (main-thread) — the loop must be on a worker.

### Security
Desktop TLS uses verified `TLSOptions::client()` (needs the engine's default CA
bundle, present in normal runs). Integrity can additionally be checked against
the PCK's per-file MD5s. Don't point this at untrusted hosts.

## How to test (desktop, once built)
    bin/godot.linuxbsd.editor.x86_64 --headless --script test_stream_pck.gd
(loads the remote pck, lists a few files, reads one, prints bytes fetched.)
