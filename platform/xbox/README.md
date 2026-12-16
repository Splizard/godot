# Xbox export platform

This folder contains the editor's exporter for the Xbox Series X and Series S,
which makes a project's pack. There is no port of the engine in it: a title for
the console is a program for Windows, so its engine is that of
`platform/windows`, built with `xbox=yes`:

```
scons platform=windows xbox=yes d3d12=no target=template_release library_type=static_library
```

which has the features `xbox` and `console` in place of `windows` and `pc`.

Nothing of Microsoft's console SDK (the GDK's Xbox extensions) is used. Without
it the engine cannot draw on the console, and a title is run with `--headless`.
It has run on Windows only, not on a console.
