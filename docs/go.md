# Using wsiannotations from Go

The package `wsiannotations` (module `github.com/wsilabs/wsiannotations`, folder `go/`)
is Go bindings over the C library, `libwsiannotations`: it reads every format the library
reads, writes the ones it writes, and has the geometry Go users have needed so far. The
rest of the C API ([wsiannotations.h](../capi/include/wsiannotations.h)) follows as Go
users need it.

## Installing

```
go get github.com/wsilabs/wsiannotations@v0.1.5
```

```go
import wsiannotations "github.com/wsilabs/wsiannotations/go"
```

There is no library to install first: cgo compiles it from the module's sources, so
building needs cgo and a C++17 compiler, and nothing else:

- **Linux:** gcc (or clang).
- **macOS:** Apple clang (the Xcode command-line tools).
- **Windows:** MinGW-w64 gcc, such as [winlibs](https://winlibs.com/) GCC 15.3 (as wsitools'
  and wsireader's Windows builds use) or MSYS2 UCRT64's (`mingw-w64-ucrt-x86_64-toolchain`).
  MSVC can't build cgo.

The first build compiles about twenty C++ files and takes a minute or two; Go caches it.

**One file on Windows.** MinGW links its C++ runtime as DLLs (`libstdc++-6.dll`,
`libgcc_s_seh-1.dll`). For a program that's one `.exe`, link it statically:

```
go build -ldflags "-extldflags -static" ./...
```

**Without a C++ compiler.** The package needs cgo. A program that should build without it
can put its use of the package behind a build tag of its own (wsitools: `nowsiannotations`).

## Reading

`Read` takes a file's bytes in any format and detects which; `ReadFile` takes a path, and
also reads 3DHISTECH SlideViewer's annotations from an MRXS slide. NDPA's coordinates are
in nm from the slide's center, so it needs the slide's geometry:

```go
doc, err := wsiannotations.ReadFile("slide.ndpi.ndpa", &wsiannotations.ReadOptions{
	Slide: &wsiannotations.Slide{Width: 51200, Height: 38144, MppX: 0.2268, MppY: 0.2268,
		OffsetXnm: 1205000, OffsetYnm: -1043000, HasOffset: true},
})
if err != nil {
	return err // an *wsiannotations.Error: errors.Is(err, &wsiannotations.Error{Status: wsiannotations.ErrNeedsSlide})
}
defer doc.Close()
for _, issue := range doc.Issues() { // what the reader fixed, skipped or couldn't use
	log.Printf("%s: %s", issue.Code, issue.Message)
}
```

A document has layers of features. `Feature` has the feature's id and properties (JSON);
`Class` is its classification's name; `Geometry` is a copy of its geometry:

```go
features, err := doc.Features(0)
for _, f := range features {
	if f.Class() == "Tumor" {
		g, err := f.Geometry()
		...
		defer g.Close()
	}
}
```

## Geometry

Geometries come from features, from GeoJSON, WKT or WKB (`FromGeoJSON`, `FromWKT`,
`FromWKB`), or from `Rect`, and go back out with `GeoJSON`, `WKT` and `WKB`. Coordinates
are level-0 pixels, y down. Measures and distances take units: nil for pixels, or
`Microns(mpp)` for µm.

The operations so far are `Union`, `Difference`, `Intersection`, `Offset` (areas),
`Buffer` (lines), `Simplify`, `MakeValid`, `ClipByRect`, `Area`, `Length`, `Bounds`,
`IsValid`, `Distance` and `Holds` with a `Predicate` (`Intersects`, `Within`, `Covers`,
...). [operations.md](../operations.md) says what each does.

[example_test.go](../go/example_test.go) is a worked example that runs as a test: it
finds the tiles of a slide that its annotations touch, with a margin. That's what wsitools'
`sparsify --mask` does.

## Memory and threads

Documents and geometries hold memory the library allocated. `Close` frees it (twice is
allowed). A finalizer frees what isn't closed, but only when the garbage collector gets to
it, which is late for large documents.

The library keeps its last error per thread; each call reads it on the thread the call ran
on, so one goroutine's error never shows up in another's. Use a document or geometry from
one goroutine at a time.

## Building and testing here

```
go test ./go/
```

The tests read every corpus sample and compare it with its expected reading, as the C++
and Python tests do. They also check that the cgo build compiles the same sources as
`CMakeLists.txt`, at the same version. CI runs them on Linux (gcc), macOS (Apple clang)
and Windows (winlibs gcc, and MSYS2 UCRT64 gcc).
