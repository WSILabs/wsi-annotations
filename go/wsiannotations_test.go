package wsiannotations

import (
	"encoding/json"
	"errors"
	"fmt"
	"math"
	"os"
	"path/filepath"
	"reflect"
	"regexp"
	"sort"
	"strings"
	"testing"
)

const root = ".."

func slides(t *testing.T) map[string]*Slide {
	t.Helper()
	var f struct {
		Slides []struct {
			Name     string         `json:"name"`
			Geometry map[string]any `json:"geometry"`
		} `json:"slides"`
	}
	data, err := os.ReadFile(filepath.Join(root, "corpus", "slides.json"))
	if err != nil {
		t.Fatal(err)
	}
	if err := json.Unmarshal(data, &f); err != nil {
		t.Fatal(err)
	}
	out := map[string]*Slide{}
	for _, s := range f.Slides {
		num := func(k string) (float64, bool) { v, ok := s.Geometry[k].(float64); return v, ok }
		w, _ := num("width")
		h, _ := num("height")
		mx, _ := num("mppX")
		my, _ := num("mppY")
		ox, hasX := num("offsetXnm")
		oy, hasY := num("offsetYnm")
		stem := strings.TrimSuffix(s.Name, filepath.Ext(s.Name))
		out[stem] = &Slide{Width: w, Height: h, MppX: mx, MppY: my, OffsetXnm: ox, OffsetYnm: oy, HasOffset: hasX && hasY}
	}
	return out
}

type sample struct {
	path, stem, expected string
}

// The corpus's format samples with an expected reading, as python/tests/test_corpus.py
// finds them: formats/<format>/<slide>.<case>.<ext>.
func samples(t *testing.T, known map[string]*Slide) []sample {
	t.Helper()
	var out []sample
	for _, ext := range []string{".xml", ".ndpa", ".annotations", ".json", ".dcm", ".geojson", ".slideviewer"} {
		paths, _ := filepath.Glob(filepath.Join(root, "corpus", "formats", "*", "*"+ext))
		sort.Strings(paths)
		for _, p := range paths {
			name := filepath.Base(p)
			stem := strings.SplitN(name, ".", 2)[0]
			for s := range known {
				if strings.HasPrefix(name, s+".") && len(s) > len(stem) {
					stem = s
				}
			}
			c := strings.TrimSuffix(strings.TrimPrefix(name, stem+"."), ext)
			if c == "" || strings.Contains(c, ".") || c == "svs" || c == "ndpi" || c == "bif" {
				continue
			}
			expected := filepath.Join(filepath.Dir(p), stem+"."+c+".expected.json")
			if _, err := os.Stat(expected); err == nil {
				out = append(out, sample{p, stem, expected})
			}
		}
	}
	return out
}

// corpus/README.md's comparison: key order ignored, numbers within tol.
func same(a, b any, tol float64, path string) error {
	switch x := a.(type) {
	case float64:
		y, ok := b.(float64)
		if !ok || math.Abs(x-y) > tol {
			return fmt.Errorf("%s: %v != %v", path, a, b)
		}
	case map[string]any:
		y, ok := b.(map[string]any)
		if !ok || len(x) != len(y) {
			return fmt.Errorf("%s: objects differ", path)
		}
		for k, v := range x {
			w, ok := y[k]
			if !ok {
				return fmt.Errorf("%s: no %q", path, k)
			}
			if err := same(v, w, tol, path+"/"+k); err != nil {
				return err
			}
		}
	case []any:
		y, ok := b.([]any)
		if !ok || len(x) != len(y) {
			return fmt.Errorf("%s: lengths differ", path)
		}
		for i := range x {
			if err := same(x[i], y[i], tol, fmt.Sprintf("%s/%d", path, i)); err != nil {
				return err
			}
		}
	default:
		if !reflect.DeepEqual(a, b) {
			return fmt.Errorf("%s: %v != %v", path, a, b)
		}
	}
	return nil
}

func TestCorpusSamplesReadAsExpected(t *testing.T) {
	known := slides(t)
	all := samples(t, known)
	if len(all) < 20 {
		t.Fatalf("only %d samples found", len(all))
	}
	for _, s := range all {
		t.Run(filepath.ToSlash(s.path[len(root)+1:]), func(t *testing.T) {
			doc, err := ReadFile(s.path, &ReadOptions{Slide: known[s.stem], ReproducibleIDs: true})
			if err != nil {
				t.Fatal(err)
			}
			defer doc.Close()
			ours, err := doc.JSON(nil)
			if err != nil {
				t.Fatal(err)
			}
			var got, want map[string]any
			if err := json.Unmarshal(ours, &got); err != nil {
				t.Fatal(err)
			}
			data, _ := os.ReadFile(s.expected)
			if err := json.Unmarshal(data, &want); err != nil {
				t.Fatal(err)
			}
			delete(got, "wsiAnnotations") // the writer is ours
			delete(want, "wsiAnnotations")
			tol := 1e-6
			if doc.Format() == "ndpa" {
				tol = 1e-3
			}
			if err := same(want, got, tol, ""); err != nil {
				t.Fatal(err)
			}
		})
	}
}

// What wsitools' sparsify --mask does: the features of a class, united, grown by a margin,
// then which tiles they touch.
func TestMaskTiles(t *testing.T) {
	doc, err := Read([]byte(`{"type": "FeatureCollection", "features": [
	  {"type": "Feature", "properties": {"classification": {"name": "Tumor"}},
	   "geometry": {"type": "Polygon", "coordinates": [[[10, 10], [90, 10], [90, 90], [10, 90], [10, 10]]]}},
	  {"type": "Feature", "properties": {"classification": {"name": "Tumor"}},
	   "geometry": {"type": "Polygon", "coordinates": [[[80, 80], [150, 80], [150, 150], [80, 150], [80, 80]]]}},
	  {"type": "Feature", "properties": {"classification": {"name": "Stroma"}},
	   "geometry": {"type": "Polygon", "coordinates": [[[300, 300], [400, 300], [400, 400], [300, 400], [300, 300]]]}}
	]}`), nil)
	if err != nil {
		t.Fatal(err)
	}
	defer doc.Close()
	if doc.Format() != "geojson" || doc.LayerCount() != 1 || doc.FeatureCount(0) != 3 {
		t.Fatalf("format %q, %d layers, %d features", doc.Format(), doc.LayerCount(), doc.FeatureCount(0))
	}
	features, err := doc.Features(0)
	if err != nil {
		t.Fatal(err)
	}
	var tumor []*Geometry
	for _, f := range features {
		if f.Class() != "Tumor" {
			continue
		}
		g, err := f.Geometry()
		if err != nil {
			t.Fatal(err)
		}
		defer g.Close()
		valid, err := g.MakeValid()
		if err != nil {
			t.Fatal(err)
		}
		defer valid.Close()
		tumor = append(tumor, valid)
	}
	mask, err := Union(tumor...)
	if err != nil {
		t.Fatal(err)
	}
	defer mask.Close()
	area, _ := mask.Area(nil)
	if want := 80.0*80 + 70*70 - 10*10; math.Abs(area-want) > 1e-6 {
		t.Fatalf("united area %v, want %v", area, want)
	}
	grown, err := mask.Offset(20, JoinRound, 2, nil)
	if err != nil {
		t.Fatal(err)
	}
	defer grown.Close()
	x0, y0, x1, y1, err := grown.Bounds()
	if err != nil || math.Abs(x0+10) > 1e-6 || math.Abs(y0+10) > 1e-6 || math.Abs(x1-170) > 1e-6 || math.Abs(y1-170) > 1e-6 {
		t.Fatalf("bounds %v %v %v %v, %v", x0, y0, x1, y1, err)
	}
	var touched []string
	for ty := 0.0; ty < 512; ty += 128 {
		for tx := 0.0; tx < 512; tx += 128 {
			tile, err := Rect(tx, ty, tx+128, ty+128)
			if err != nil {
				t.Fatal(err)
			}
			hit, err := grown.Intersects(tile)
			tile.Close()
			if err != nil {
				t.Fatal(err)
			}
			if hit {
				touched = append(touched, fmt.Sprintf("%v,%v", tx, ty))
			}
		}
	}
	if want := []string{"0,0", "128,0", "0,128", "128,128"}; !reflect.DeepEqual(touched, want) {
		t.Fatalf("tiles %v, want %v", touched, want)
	}
}

func TestGeometryRoundTrips(t *testing.T) {
	g, err := FromWKT("POLYGON ((0 0, 10 0, 10 10, 0 10, 0 0), (2 2, 4 2, 4 4, 2 4, 2 2))")
	if err != nil {
		t.Fatal(err)
	}
	defer g.Close()
	wkt, _ := g.WKT()
	gj, _ := g.GeoJSON()
	wkb, _ := g.WKB()
	for _, h := range []func() (*Geometry, error){
		func() (*Geometry, error) { return FromGeoJSON(gj) },
		func() (*Geometry, error) { return FromWKB(wkb) },
	} {
		back, err := h()
		if err != nil {
			t.Fatal(err)
		}
		again, _ := back.WKT()
		back.Close()
		if again != wkt {
			t.Fatalf("%s, want %s", again, wkt)
		}
	}
	if a, _ := g.Area(nil); a != 96 {
		t.Fatalf("area %v", a)
	}
	if a, _ := g.Area(Microns(0.5)); a != 24 {
		t.Fatalf("area in µm² %v", a)
	}
	bow, _ := FromWKT("POLYGON ((0 0, 10 10, 10 0, 0 10, 0 0))")
	defer bow.Close()
	if ok, why, err := bow.IsValid(); ok || why == "" || err != nil {
		t.Fatalf("a bow tie: valid %v, %q, %v", ok, why, err)
	}
}

func TestErrors(t *testing.T) {
	_, err := Read([]byte("not annotations"), nil)
	var e *Error
	if !errors.As(err, &e) || e.Status != ErrParse || e.Message == "" {
		t.Fatalf("%#v", err)
	}
	if !errors.Is(err, &Error{Status: ErrParse}) {
		t.Fatal("errors.Is by status")
	}
	line, _ := FromWKT("LINESTRING (0 0, 10 0)")
	defer line.Close()
	if _, err := Union(line); !errors.Is(err, &Error{Status: ErrGeometry}) {
		t.Fatalf("a line united: %v", err)
	}
	ndpa, _ := os.ReadFile(filepath.Join(root, "corpus", "formats", "ndpa", "CMU-1.one-of-each.ndpa"))
	if _, err := Read(ndpa, nil); !errors.Is(err, &Error{Status: ErrNeedsSlide}) {
		t.Fatalf("NDPA without the slide: %v", err)
	}
}

func TestIssuesAndWriting(t *testing.T) {
	doc, err := Read([]byte(`<Annotations MicronsPerPixel="0,5"><Annotation Id="1" Type="4" LineColor="65280"><Regions>
	  <Region Id="1" Type="0"><Vertices><Vertex X="10,5" Y="10"/><Vertex X="20" Y="10"/><Vertex X="20" Y="20"/></Vertices></Region>
	</Regions></Annotation></Annotations>`), nil)
	if err != nil {
		t.Fatal(err)
	}
	defer doc.Close()
	issues := doc.Issues()
	if len(issues) != 1 || issues[0].Code != "decimal-comma" || issues[0].Severity != Warning {
		t.Fatalf("%+v", issues)
	}
	u, err := doc.Units()
	if err != nil || u.MppX != 0.5 {
		t.Fatalf("%v %v", u, err)
	}
	out, drops, err := doc.Write("asap", nil)
	if err != nil || !strings.Contains(string(out), "<ASAP_Annotations") {
		t.Fatalf("%v %s", err, out)
	}
	_ = drops
	if _, _, err := doc.Write("no-such-format", nil); err == nil {
		t.Fatal("an unknown format written")
	}
}

// The cgo build compiles what CMake does: a cc_ file here for each of CMakeLists.txt's
// sources (but for the browser's), and the version CMake gives the library.
func TestBuildMatchesCMake(t *testing.T) {
	cmake, err := os.ReadFile(filepath.Join(root, "CMakeLists.txt"))
	if err != nil {
		t.Fatal(err)
	}
	want := map[string]bool{}
	for _, m := range regexp.MustCompile(`(?:core|capi|third_party)/[\w./+-]+\.(?:cpp|c)\b`).FindAllString(string(cmake), -1) {
		want[m] = true
	}
	got := map[string]bool{}
	wrappers, _ := filepath.Glob("cc_*.c*")
	include := regexp.MustCompile(`(?m)^#include "\.\./([^"]+)"`)
	for _, w := range wrappers {
		data, _ := os.ReadFile(w)
		m := include.FindSubmatch(data)
		if m == nil {
			t.Fatalf("%s includes no source", w)
		}
		got[string(m[1])] = true
	}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("cc_ files compile %v; CMakeLists.txt builds %v", keys(got), keys(want))
	}
	version := regexp.MustCompile(`project\(wsiannotations VERSION (\S+)`).FindSubmatch(cmake)
	if version == nil || Version() != string(version[1]) {
		t.Fatalf("the library says %s, CMakeLists.txt %s", Version(), version)
	}
}

func keys(m map[string]bool) []string {
	var out []string
	for k := range m {
		out = append(out, k)
	}
	sort.Strings(out)
	return out
}

func TestGroupsAsClasses(t *testing.T) {
	data, err := os.ReadFile(filepath.Join(root, "corpus", "formats", "asap", "CMU-1-Small-Region.regrouped.xml"))
	if err != nil {
		t.Fatal(err)
	}
	for _, as := range []bool{false, true} {
		doc, err := Read(data, &ReadOptions{GroupsAsClasses: as})
		if err != nil {
			t.Fatal(err)
		}
		f, err := doc.Feature(1, 0) // in "pink group"
		doc.Close()
		if err != nil {
			t.Fatal(err)
		}
		if want := map[bool]string{false: "", true: "pink group"}[as]; f.Class() != want {
			t.Fatalf("GroupsAsClasses %v: class %q, want %q", as, f.Class(), want)
		}
	}
}
