# Xbox platform port

This folder contains the editor's exporter for the Xbox Series X and Series S,
which makes a project's pack, and the console's screen as a display server. The
rest of the engine is that of `platform/windows`, as a title for the console is
a program for Windows, built with `xbox=yes`:

```
scons platform=windows xbox=yes d3d12=yes target=template_release library_type=static_library
```

which has the features `xbox` and `console` in place of `windows` and `pc`.

It draws with the console's Direct3D 12, with the Forward+ and Mobile renderers:
see `drivers/d3d12/xbox`. An export has the project's shaders compiled in it.
With `--headless` nothing is drawn.

Nothing of Microsoft's console SDK (the GDK's Xbox extensions) is used. The
engine has run in an emulator of the console only, not on one. Controllers are
not there yet.
