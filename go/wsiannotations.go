// Package wsiannotations reads, writes and measures whole-slide image annotations: Go
// bindings over libwsiannotations, the wsiannotations library's C API
// (capi/include/wsiannotations.h).
//
// cgo compiles the library from this module's own sources, so building needs a C++17
// compiler and nothing else: gcc on Linux, Apple clang on macOS, MinGW gcc (msys2) on
// Windows. Coordinates are level-0 pixels of the slide, y down.
//
// Documents and geometries hold memory the library allocated: Close them when done. A
// finalizer frees what isn't closed, but not promptly.
package wsiannotations

/*
#cgo CFLAGS: -DWSIANNOTATIONS_STATIC -I${SRCDIR}/../capi/include -I${SRCDIR}/../third_party/yyjson
#cgo CXXFLAGS: -std=c++17 -DWSIANNOTATIONS_STATIC -I${SRCDIR}/../capi/include -I${SRCDIR}/../core/include
#cgo CXXFLAGS: -I${SRCDIR}/../core/src -I${SRCDIR}/../core/geometry/include -I${SRCDIR}/../third_party/clipper2/include
#cgo CXXFLAGS: -I${SRCDIR}/../third_party/yyjson -I${SRCDIR}/../third_party/pugixml
#include <stdlib.h>
#include <string.h>
#include "wsiannotations.h"
*/
import "C"

import (
	"encoding/json"
	"fmt"
	"math"
	"path/filepath"
	"runtime"
	"unsafe"
)

// Version is the library's version, such as "0.1.2"; SpecVersion the spec version documents
// are written in, such as "1.0".
func Version() string     { return C.GoString(C.wsiannotations_version()) }
func SpecVersion() string { return C.GoString(C.wsiannotations_spec_version()) }

// Status is what a failed call returns, as the C API's wsiannotations_status.
type Status int

const (
	ErrInvalidArgument    Status = C.WSIANNOTATIONS_ERROR_INVALID_ARGUMENT
	ErrParse              Status = C.WSIANNOTATIONS_ERROR_PARSE
	ErrUnsupportedVersion Status = C.WSIANNOTATIONS_ERROR_UNSUPPORTED_VERSION
	ErrGeometry           Status = C.WSIANNOTATIONS_ERROR_GEOMETRY
	ErrNeedsSlide         Status = C.WSIANNOTATIONS_ERROR_NEEDS_SLIDE
	ErrFile               Status = C.WSIANNOTATIONS_ERROR_FILE
	ErrInternal           Status = C.WSIANNOTATIONS_ERROR_INTERNAL
)

// Error is a failed call: its status and the library's message (wsiannotations_last_error).
type Error struct {
	Status  Status
	Message string
}

func (e *Error) Error() string { return "wsiannotations: " + e.Message }

// Is lets errors.Is match an *Error by its status: errors.Is(err, &Error{Status: ErrParse}).
func (e *Error) Is(target error) bool {
	t, ok := target.(*Error)
	return ok && t.Status == e.Status
}

// call runs f, a C API call, and turns its status into an error. The library's last error is
// kept per thread, so the goroutine stays on one thread from the call to reading it.
func call(f func() C.wsiannotations_status) error {
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	if s := f(); s != C.WSIANNOTATIONS_OK {
		return &Error{Status: Status(s), Message: C.GoString(C.wsiannotations_last_error())}
	}
	return nil
}

// take copies a buffer the library returned and frees it.
func take(p unsafe.Pointer, size C.size_t) []byte {
	defer C.wsiannotations_free(p)
	if p == nil {
		return nil
	}
	return C.GoBytes(p, C.int(size))
}

// cbytes is data for the length of a call, as the C API takes it.
func cbytes(data []byte) (*C.char, C.size_t) {
	if len(data) == 0 {
		return nil, 0
	}
	return (*C.char)(unsafe.Pointer(&data[0])), C.size_t(len(data))
}

func cstring(s string) *C.char {
	if s == "" {
		return nil
	}
	return C.CString(s)
}

func free(p *C.char) {
	if p != nil {
		C.free(unsafe.Pointer(p))
	}
}

// ---- slides and units ----

// Slide is a slide's geometry, from the slide itself: what formats in physical units need
// (NDPA: all six) and what wins over a file's own values. A zero Width, Height, MppX or MppY
// is unknown; the offsets (Hamamatsu: the image center's offset from the slide center, in
// nm) are known only with HasOffset.
type Slide struct {
	Width, Height        float64 // level-0 size in px
	MppX, MppY           float64 // µm per level-0 px
	OffsetXnm, OffsetYnm float64
	HasOffset            bool
}

func (s *Slide) c() *C.wsiannotations_slide {
	if s == nil {
		return nil
	}
	known := func(v float64) C.double {
		if v > 0 {
			return C.double(v)
		}
		return C.double(math.NaN())
	}
	out := &C.wsiannotations_slide{width: known(s.Width), height: known(s.Height), mpp_x: known(s.MppX),
		mpp_y: known(s.MppY), offset_x_nm: C.double(math.NaN()), offset_y_nm: C.double(math.NaN())}
	if s.HasOffset {
		out.offset_x_nm, out.offset_y_nm = C.double(s.OffsetXnm), C.double(s.OffsetYnm)
	}
	return out
}

// Units are what distances and measurements are in: nil means level-0 pixels; otherwise µm,
// with the slide's µm per pixel (both positive).
type Units struct {
	MppX, MppY float64
}

// Microns is units in µm for a slide with mpp µm per pixel, both ways.
func Microns(mpp float64) *Units { return &Units{MppX: mpp, MppY: mpp} }

func (u *Units) c() *C.wsiannotations_units {
	if u == nil {
		return nil
	}
	return &C.wsiannotations_units{mpp_x: C.double(u.MppX), mpp_y: C.double(u.MppY)}
}

// ---- documents ----

// ReadOptions are a read's choices; nil is the defaults.
type ReadOptions struct {
	// Name names the layer GeoJSON input goes in ("" is "Annotations").
	Name string
	// Slide is the slide's geometry; NDPA can't be read without it.
	Slide *Slide
	// BestEffort reads a newer major spec version as well as it can.
	BestEffort bool
	// ReproducibleIDs makes generated ids count from 0, not from the clock (for tests).
	ReproducibleIDs bool
	// GroupsAsClasses makes Aperio and HALO layers and ASAP groups classes as well as layers,
	// for files whose groups say what a feature is ("Tumor"): each named group is a class
	// of its name (no color: features keep their layer's), given to its features that have
	// none (formats.md, "Groups as classes"). Other formats ignore it.
	GroupsAsClasses bool
}

func (o *ReadOptions) flags() C.int {
	var f C.int
	if o != nil && o.BestEffort {
		f |= C.WSIANNOTATIONS_READ_BEST_EFFORT
	}
	if o != nil && o.ReproducibleIDs {
		f |= C.WSIANNOTATIONS_READ_REPRODUCIBLE_IDS
	}
	if o != nil && o.GroupsAsClasses {
		f |= C.WSIANNOTATIONS_READ_GROUPS_AS_CLASSES
	}
	return f
}

func (o *ReadOptions) name() string {
	if o == nil {
		return ""
	}
	return o.Name
}

func (o *ReadOptions) slide() *Slide {
	if o == nil {
		return nil
	}
	return o.Slide
}

// Document is an annotation document in the canonical model, as read from any format.
type Document struct {
	h      *C.wsiannotations_document
	format string
}

func newDocument(h *C.wsiannotations_document, format *C.char) *Document {
	d := &Document{h: h}
	if format != nil {
		d.format = C.GoString(format)
	}
	runtime.SetFinalizer(d, (*Document).Close)
	return d
}

// Read reads any supported format, detected from its content: canonical JSON, plain or
// QuPath GeoJSON, Aperio, HALO, ASAP or BioImagene XML, HistomicsTK JSON, Hamamatsu NDPA,
// DICOM bulk annotations or 3DHISTECH SlideMaster XML. Small problems are fixed or skipped
// and listed in the document's Issues.
func Read(data []byte, opts *ReadOptions) (*Document, error) {
	name := cstring(opts.name())
	defer free(name)
	p, n := cbytes(data)
	var h *C.wsiannotations_document
	var format *C.char
	err := call(func() C.wsiannotations_status {
		return C.wsiannotations_document_read(p, n, name, opts.slide().c(), opts.flags(), &h, &format)
	})
	runtime.KeepAlive(data)
	if err != nil {
		return nil, err
	}
	return newDocument(h, format), nil
}

// ReadJSON reads canonical JSON or GeoJSON alone (a FeatureCollection, a Feature or a bare
// array of features, in one layer named by opts.Name).
func ReadJSON(data []byte, opts *ReadOptions) (*Document, error) {
	name := cstring(opts.name())
	defer free(name)
	p, n := cbytes(data)
	var h *C.wsiannotations_document
	err := call(func() C.wsiannotations_status {
		return C.wsiannotations_document_read_json(p, n, name, opts.flags(), &h)
	})
	runtime.KeepAlive(data)
	if err != nil {
		return nil, err
	}
	return newDocument(h, nil), nil
}

// ReadFile reads a file as Read does, or 3DHISTECH SlideViewer's annotations from an MRXS
// slide (path its .mrxs file or its data folder). GeoJSON's layer is named after the file
// unless opts.Name says otherwise, as in Python's Document.read. A file that can't be read
// is ErrFile.
func ReadFile(path string, opts *ReadOptions) (*Document, error) {
	cpath := C.CString(path)
	defer free(cpath)
	n := opts.name()
	if n == "" {
		n = filepath.Base(path)
	}
	name := cstring(n)
	defer free(name)
	var h *C.wsiannotations_document
	var format *C.char
	err := call(func() C.wsiannotations_status {
		return C.wsiannotations_document_read_file(cpath, name, opts.slide().c(), opts.flags(), &h, &format)
	})
	if err != nil {
		return nil, err
	}
	return newDocument(h, format), nil
}

// Close frees the document. Closing twice is allowed.
func (d *Document) Close() {
	if d.h != nil {
		C.wsiannotations_document_free(d.h)
		d.h = nil
		runtime.SetFinalizer(d, nil)
	}
}

// Format is the format the document was read from: "json", "geojson", "qupath", "aperio",
// ... ("" for ReadJSON).
func (d *Document) Format() string { return d.format }

// Severity is an issue's: a warning, or an error that cost part of the document.
type Severity int

const (
	Warning Severity = C.WSIANNOTATIONS_WARNING
	Failure Severity = C.WSIANNOTATIONS_ERROR
)

// Issue is something the reader fixed, skipped or couldn't use.
type Issue struct {
	Severity Severity
	Code     string // stable, such as "feature-skipped"
	Message  string
	Path     string // where in the input, as a JSON pointer or the format's own path
}

// Issues lists what the reader fixed, skipped or couldn't use.
func (d *Document) Issues() []Issue {
	n := int(C.wsiannotations_document_issue_count(d.h))
	out := make([]Issue, 0, n)
	for i := 0; i < n; i++ {
		var sev C.wsiannotations_severity
		var code, message, path *C.char
		if call(func() C.wsiannotations_status {
			return C.wsiannotations_document_issue(d.h, C.size_t(i), &sev, &code, &message, &path)
		}) == nil {
			out = append(out, Issue{Severity(sev), C.GoString(code), C.GoString(message), C.GoString(path)})
		}
	}
	runtime.KeepAlive(d)
	return out
}

// Units are the µm per pixel in the document's slide block (the slide itself, when at hand,
// is better). An error when the block or either value is missing.
func (d *Document) Units() (*Units, error) {
	var u C.wsiannotations_units
	err := call(func() C.wsiannotations_status { return C.wsiannotations_document_units(d.h, &u) })
	runtime.KeepAlive(d)
	if err != nil {
		return nil, err
	}
	return &Units{MppX: float64(u.mpp_x), MppY: float64(u.mpp_y)}, nil
}

// LayerCount is how many layers the document has; FeatureCount how many features a layer
// has (0 for a layer out of range).
func (d *Document) LayerCount() int {
	n := int(C.wsiannotations_document_layer_count(d.h))
	runtime.KeepAlive(d)
	return n
}

func (d *Document) FeatureCount(layer int) int {
	if layer < 0 {
		return 0
	}
	n := int(C.wsiannotations_layer_feature_count(d.h, C.size_t(layer)))
	runtime.KeepAlive(d)
	return n
}

// Feature is a feature's id and properties. Its geometry is a copy, made on request.
type Feature struct {
	doc          *Document
	layer, index int
	ID           string
	// Properties is the feature's properties, a JSON object.
	Properties json.RawMessage
}

// Feature is a layer's feature by index.
func (d *Document) Feature(layer, index int) (*Feature, error) {
	if layer < 0 || index < 0 {
		return nil, &Error{Status: ErrInvalidArgument, Message: fmt.Sprintf("no feature %d of layer %d", index, layer)}
	}
	var id *C.char
	var props *C.char
	var size C.size_t
	err := call(func() C.wsiannotations_status {
		if s := C.wsiannotations_feature_id(d.h, C.size_t(layer), C.size_t(index), &id); s != C.WSIANNOTATIONS_OK {
			return s
		}
		return C.wsiannotations_feature_properties_json(d.h, C.size_t(layer), C.size_t(index), &props, &size)
	})
	if err != nil {
		return nil, err
	}
	f := &Feature{doc: d, layer: layer, index: index, ID: C.GoString(id)}
	f.Properties = take(unsafe.Pointer(props), size)
	runtime.KeepAlive(d)
	return f, nil
}

// Features are a layer's features, in order.
func (d *Document) Features(layer int) ([]*Feature, error) {
	n := d.FeatureCount(layer)
	out := make([]*Feature, 0, n)
	for i := 0; i < n; i++ {
		f, err := d.Feature(layer, i)
		if err != nil {
			return nil, err
		}
		out = append(out, f)
	}
	return out, nil
}

// Geometry is a copy of the feature's geometry; Close it when done.
func (f *Feature) Geometry() (*Geometry, error) {
	var g *C.wsiannotations_geometry
	err := call(func() C.wsiannotations_status {
		return C.wsiannotations_feature_geometry(f.doc.h, C.size_t(f.layer), C.size_t(f.index), &g)
	})
	runtime.KeepAlive(f.doc)
	if err != nil {
		return nil, err
	}
	return newGeometry(g), nil
}

// Class is the name of the feature's class (its classification), or "" when it has none.
func (f *Feature) Class() string {
	var p struct {
		Classification struct {
			Name string `json:"name"`
		} `json:"classification"`
	}
	if json.Unmarshal(f.Properties, &p) != nil {
		return ""
	}
	return p.Classification.Name
}

// WriteOptions are a write's choices; nil is the defaults.
type WriteOptions struct {
	// Pretty indents JSON output.
	Pretty bool
	// SkipNegative leaves holes and negative features out of "asap" and "ndpa", which have
	// neither, rather than writing each as a polygon of its own (reported either way).
	SkipNegative bool
	// Slide is the slide's geometry, for "ndpa" (else the document's slide block).
	Slide *Slide
}

func (o *WriteOptions) flags() C.int {
	var f C.int
	if o != nil && o.Pretty {
		f |= C.WSIANNOTATIONS_WRITE_PRETTY
	}
	if o != nil && o.SkipNegative {
		f |= C.WSIANNOTATIONS_WRITE_SKIP_NEGATIVE
	}
	return f
}

// Drop is something a format couldn't hold.
type Drop struct {
	Where  string `json:"where"`
	What   string `json:"what"`
	Detail string `json:"detail"`
}

// JSON writes the document as canonical JSON.
func (d *Document) JSON(opts *WriteOptions) ([]byte, error) {
	var out *C.char
	var size C.size_t
	err := call(func() C.wsiannotations_status {
		return C.wsiannotations_document_write_json(d.h, opts.flags(), &out, &size)
	})
	runtime.KeepAlive(d)
	if err != nil {
		return nil, err
	}
	return take(unsafe.Pointer(out), size), nil
}

// Write writes the document in a format: "json", "geojson", "qupath", "histomicstk",
// "aperio", "asap" or "ndpa", with what the format couldn't hold.
func (d *Document) Write(format string, opts *WriteOptions) ([]byte, []Drop, error) {
	cformat := C.CString(format)
	defer free(cformat)
	var slide *Slide
	if opts != nil {
		slide = opts.Slide
	}
	var out, drops *C.char
	var size C.size_t
	err := call(func() C.wsiannotations_status {
		return C.wsiannotations_document_write(d.h, cformat, slide.c(), opts.flags(), &out, &size, &drops)
	})
	runtime.KeepAlive(d)
	if err != nil {
		return nil, nil, err
	}
	data := take(unsafe.Pointer(out), size)
	var dropped []Drop
	if err := json.Unmarshal(take(unsafe.Pointer(drops), C.size_t(C.strlen(drops))), &dropped); err != nil {
		return nil, nil, err
	}
	return data, dropped, nil
}
