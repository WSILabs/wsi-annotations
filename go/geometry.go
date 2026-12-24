package wsiannotations

/*
#include <stdlib.h>
#include "wsiannotations.h"
*/
import "C"

import (
	"runtime"
	"strconv"
	"unsafe"
)

// Geometry is a Point, LineString, Polygon or their Multi kinds, in level-0 pixels.
// Operations return new geometries; Close each when done.
type Geometry struct {
	h *C.wsiannotations_geometry
}

func newGeometry(h *C.wsiannotations_geometry) *Geometry {
	g := &Geometry{h: h}
	runtime.SetFinalizer(g, (*Geometry).Close)
	return g
}

// Close frees the geometry. Closing twice is allowed.
func (g *Geometry) Close() {
	if g.h != nil {
		C.wsiannotations_geometry_free(g.h)
		g.h = nil
		runtime.SetFinalizer(g, nil)
	}
}

// one runs an operation that makes one geometry.
func one(f func(out **C.wsiannotations_geometry) C.wsiannotations_status, keep ...any) (*Geometry, error) {
	var out *C.wsiannotations_geometry
	err := call(func() C.wsiannotations_status { return f(&out) })
	runtime.KeepAlive(keep)
	if err != nil {
		return nil, err
	}
	return newGeometry(out), nil
}

// FromGeoJSON makes a geometry from a GeoJSON geometry object (Point ... MultiPolygon).
func FromGeoJSON(data []byte) (*Geometry, error) {
	p, n := cbytes(data)
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_geometry_from_geojson(p, n, out)
	}, data)
}

// FromWKT makes a geometry from well-known text (Z, M and an SRID=n; prefix are dropped).
func FromWKT(text string) (*Geometry, error) {
	data := []byte(text)
	p, n := cbytes(data)
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_geometry_from_wkt(p, n, out)
	}, data)
}

// FromWKB makes a geometry from well-known binary (either byte order; Z and M dropped).
func FromWKB(data []byte) (*Geometry, error) {
	var p *C.uchar
	if len(data) > 0 {
		p = (*C.uchar)(unsafe.Pointer(&data[0]))
	}
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_geometry_from_wkb(p, C.size_t(len(data)), out)
	}, data)
}

// Rect is the rectangle from (x0, y0) to (x1, y1) as a Polygon: a tile, say.
func Rect(x0, y0, x1, y1 float64) (*Geometry, error) {
	n := func(v float64) string { return strconv.FormatFloat(v, 'g', -1, 64) }
	a, b, c, d := n(x0), n(y0), n(x1), n(y1)
	return FromGeoJSON([]byte(`{"type":"Polygon","coordinates":[[[` + a + `,` + b + `],[` + c + `,` + b + `],[` + c +
		`,` + d + `],[` + a + `,` + d + `],[` + a + `,` + b + `]]]}`))
}

// text runs a call that returns a string or buffer the library allocated.
func (g *Geometry) text(f func(out **C.char, size *C.size_t) C.wsiannotations_status) ([]byte, error) {
	var out *C.char
	var size C.size_t
	err := call(func() C.wsiannotations_status { return f(&out, &size) })
	runtime.KeepAlive(g)
	if err != nil {
		return nil, err
	}
	return take(unsafe.Pointer(out), size), nil
}

// GeoJSON is the geometry as a GeoJSON geometry object.
func (g *Geometry) GeoJSON() ([]byte, error) {
	return g.text(func(out **C.char, size *C.size_t) C.wsiannotations_status {
		return C.wsiannotations_geometry_to_geojson(g.h, out, size)
	})
}

// WKT is the geometry as well-known text, shapely's form, 2D.
func (g *Geometry) WKT() (string, error) {
	b, err := g.text(func(out **C.char, size *C.size_t) C.wsiannotations_status {
		return C.wsiannotations_geometry_to_wkt(g.h, out, size)
	})
	return string(b), err
}

// WKB is the geometry as well-known binary: little-endian, ISO, 2D.
func (g *Geometry) WKB() ([]byte, error) {
	return g.text(func(out **C.char, size *C.size_t) C.wsiannotations_status {
		return C.wsiannotations_geometry_to_wkb(g.h, (**C.uchar)(unsafe.Pointer(out)), size)
	})
}

// number runs a call that returns one number.
func (g *Geometry) number(f func(out *C.double) C.wsiannotations_status, keep ...any) (float64, error) {
	var out C.double
	err := call(func() C.wsiannotations_status { return f(&out) })
	runtime.KeepAlive(g)
	runtime.KeepAlive(keep)
	return float64(out), err
}

// Area is the outer rings minus the holes (0 for points and lines), in square pixels, or µm²
// with units.
func (g *Geometry) Area(units *Units) (float64, error) {
	return g.number(func(out *C.double) C.wsiannotations_status {
		return C.wsiannotations_geometry_area(g.h, units.c(), out)
	})
}

// Length is the length of lines, or the perimeter (every ring) of polygons; 0 for points.
func (g *Geometry) Length(units *Units) (float64, error) {
	return g.number(func(out *C.double) C.wsiannotations_status {
		return C.wsiannotations_geometry_length(g.h, units.c(), out)
	})
}

// Bounds is the bounding box: x0, y0, x1, y1. An error for an empty geometry.
func (g *Geometry) Bounds() (x0, y0, x1, y1 float64, err error) {
	var b [4]C.double
	err = call(func() C.wsiannotations_status { return C.wsiannotations_geometry_bounds(g.h, &b[0]) })
	runtime.KeepAlive(g)
	return float64(b[0]), float64(b[1]), float64(b[2]), float64(b[3]), err
}

// IsValid says whether the geometry is valid (OGC rules; lines and points always are), and
// if not, why.
func (g *Geometry) IsValid() (bool, string, error) {
	var valid C.int
	var why string
	err := call(func() C.wsiannotations_status {
		var reason *C.char
		var where [2]C.double
		s := C.wsiannotations_is_valid(g.h, &valid, &reason, &where[0])
		if s == C.WSIANNOTATIONS_OK && valid == 0 && reason != nil {
			why = C.GoString(reason) // the library's only until the next call on this thread
		}
		return s
	})
	runtime.KeepAlive(g)
	return valid != 0, why, err
}

// ---- operations ----
// Booleans, offset and split take polygons and multipolygons ("areas"); buffer takes lines;
// the wrong kind is ErrGeometry. Area results are a Polygon, or a MultiPolygon when there
// are several pieces or none.

// Union is the union of areas.
func Union(areas ...*Geometry) (*Geometry, error) {
	hs := make([]*C.wsiannotations_geometry, len(areas))
	for i, a := range areas {
		hs[i] = a.h
	}
	var p **C.wsiannotations_geometry
	if len(hs) > 0 {
		p = &hs[0]
	}
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_union(p, C.size_t(len(hs)), out)
	}, areas, hs)
}

// Difference is g minus b.
func (g *Geometry) Difference(b *Geometry) (*Geometry, error) {
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_difference(g.h, b.h, out)
	}, g, b)
}

// Intersection is what g and b share.
func (g *Geometry) Intersection(b *Geometry) (*Geometry, error) {
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_intersection(g.h, b.h, out)
	}, g, b)
}

// Join is how offset and buffered outlines turn corners.
type Join int

const (
	JoinRound  Join = C.WSIANNOTATIONS_JOIN_ROUND
	JoinMiter  Join = C.WSIANNOTATIONS_JOIN_MITER
	JoinSquare Join = C.WSIANNOTATIONS_JOIN_SQUARE
	JoinBevel  Join = C.WSIANNOTATIONS_JOIN_BEVEL
)

// End is how buffered lines end.
type End int

const (
	EndRound  End = C.WSIANNOTATIONS_END_ROUND
	EndFlat   End = C.WSIANNOTATIONS_END_FLAT
	EndSquare End = C.WSIANNOTATIONS_END_SQUARE
)

// Offset grows (distance > 0) or shrinks (< 0) areas, merged first. miterLimit (JoinMiter:
// how far a spike may reach, in distances) is usually 2.
func (g *Geometry) Offset(distance float64, join Join, miterLimit float64, units *Units) (*Geometry, error) {
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_offset(g.h, C.double(distance), C.wsiannotations_join(join), C.double(miterLimit),
			units.c(), out)
	}, g)
}

// Buffer is the area within distance of lines, on both sides.
func (g *Geometry) Buffer(distance float64, join Join, end End, miterLimit float64, units *Units) (*Geometry, error) {
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_buffer(g.h, C.double(distance), C.wsiannotations_join(join), C.wsiannotations_end(end),
			C.double(miterLimit), units.c(), out)
	}, g)
}

// Simplify keeps fewer vertices, each within tolerance of the original; areas stay valid.
func (g *Geometry) Simplify(tolerance float64, units *Units) (*Geometry, error) {
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_simplify(g.h, C.double(tolerance), units.c(), out)
	}, g)
}

// MakeValid is valid areas covering what g encloses (each polygon read even-odd: a bow tie
// becomes two triangles, overlapping parts merge). Lines and points come back as they are.
func (g *Geometry) MakeValid() (*Geometry, error) {
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_make_valid(g.h, out)
	}, g)
}

// ClipByRect is the part of g inside the rectangle (its edges included), of g's kind (an
// empty Multi kind when nothing is inside).
func (g *Geometry) ClipByRect(x0, y0, x1, y1 float64) (*Geometry, error) {
	return one(func(out **C.wsiannotations_geometry) C.wsiannotations_status {
		return C.wsiannotations_clip_by_rect(g.h, C.double(x0), C.double(y0), C.double(x1), C.double(y1), out)
	}, g)
}

// ---- predicates ----

// Predicate is a relation between two geometries, decided on the operations' 1/256 px grid.
type Predicate int

const (
	Intersects Predicate = C.WSIANNOTATIONS_INTERSECTS
	Disjoint   Predicate = C.WSIANNOTATIONS_DISJOINT
	Touches    Predicate = C.WSIANNOTATIONS_TOUCHES    // they meet only on their boundaries
	Within     Predicate = C.WSIANNOTATIONS_WITHIN     // g is inside b, not just on its boundary
	CoveredBy  Predicate = C.WSIANNOTATIONS_COVERED_BY // no part of g is outside b
	Contains   Predicate = C.WSIANNOTATIONS_CONTAINS
	Covers     Predicate = C.WSIANNOTATIONS_COVERS
	Equals     Predicate = C.WSIANNOTATIONS_EQUALS  // the same point set
	DWithin    Predicate = C.WSIANNOTATIONS_DWITHIN // within distance of each other
)

// Holds says whether "g predicate b" holds. distance and units are for DWithin, and ignored
// otherwise.
func (g *Geometry) Holds(p Predicate, b *Geometry, distance float64, units *Units) (bool, error) {
	var out C.int
	err := call(func() C.wsiannotations_status {
		return C.wsiannotations_holds(g.h, C.wsiannotations_predicate(p), b.h, C.double(distance), units.c(), &out)
	})
	runtime.KeepAlive(g)
	runtime.KeepAlive(b)
	return out != 0, err
}

// Intersects says whether g and b share any point.
func (g *Geometry) Intersects(b *Geometry) (bool, error) { return g.Holds(Intersects, b, 0, nil) }

// Distance is the shortest distance between g and b; 0 when they intersect.
func (g *Geometry) Distance(b *Geometry, units *Units) (float64, error) {
	return g.number(func(out *C.double) C.wsiannotations_status {
		return C.wsiannotations_distance(g.h, b.h, units.c(), out)
	}, b)
}
