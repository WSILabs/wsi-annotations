// Go side of the spike: runs out/cases.txt with go-clipper2, prints results in the same
// format as cpp/harness.cpp (see there). A panic is caught per case and reported as
// "ERR panic: ...", so one crash doesn't end the run.
//
//	harness_go <cases.txt> <results.txt>
package main

import (
	"bufio"
	"fmt"
	"os"
	"sort"
	"strconv"
	"strings"
	"time"

	clipper "github.com/bolom009/go-clipper2"
)

type testCase struct {
	name                   string
	reps                   int
	op                     []string
	subjects, opens, clips clipper.Paths64
}

func clipType(s string) clipper.ClipType {
	switch s {
	case "intersection":
		return clipper.Intersection
	case "union":
		return clipper.Union
	case "difference":
		return clipper.Difference
	case "xor":
		return clipper.Xor
	}
	return clipper.NoClip
}

func fillRule(s string) clipper.FillRule {
	switch s {
	case "nonzero":
		return clipper.NonZero
	case "positive":
		return clipper.Positive
	case "negative":
		return clipper.Negative
	}
	return clipper.EvenOdd
}

func joinType(s string) clipper.JoinType {
	switch s {
	case "square":
		return clipper.Square
	case "bevel":
		return clipper.Bevel
	case "round":
		return clipper.Round
	}
	return clipper.Miter
}

func endType(s string) clipper.EndType {
	switch s {
	case "joined":
		return clipper.Joined
	case "butt":
		return clipper.Butt
	case "square":
		return clipper.SquareET
	case "round":
		return clipper.RoundET
	}
	return clipper.Polygon
}

func readPath(fields []string) clipper.Path64 {
	p := make(clipper.Path64, 0, len(fields)/2)
	for i := 0; i+1 < len(fields); i += 2 {
		x, _ := strconv.ParseInt(fields[i], 10, 64)
		y, _ := strconv.ParseInt(fields[i+1], 10, 64)
		p = append(p, clipper.Point64{X: x, Y: y})
	}
	return p
}

func float(s string) float64 {
	v, _ := strconv.ParseFloat(s, 64)
	return v
}

type result struct {
	closed, open clipper.Paths64
	tree         *clipper.PolyTree64
	err          string
}

func run(c *testCase) (r result) {
	defer func() {
		if p := recover(); p != nil {
			r = result{err: fmt.Sprintf("panic: %v", p)}
		}
	}()
	switch c.op[0] {
	case "bool":
		cl := clipper.NewClipper64()
		if len(c.subjects) > 0 {
			cl.AddPaths(c.subjects, clipper.Subject, false)
		}
		if len(c.opens) > 0 {
			cl.AddPaths(c.opens, clipper.Subject, true)
		}
		if len(c.clips) > 0 {
			cl.AddPaths(c.clips, clipper.Clip, false)
		}
		var ok bool
		if c.op[3] == "tree" {
			r.tree = clipper.NewPolyTree64()
			open := clipper.PathsD{} // go-clipper2 drops a tree's open paths (never filled)
			ok = cl.ExecutePolyTree64(clipType(c.op[1]), fillRule(c.op[2]), r.tree, &open)
		} else {
			r.closed, r.open = clipper.Paths64{}, clipper.Paths64{}
			ok = cl.ExecuteOC(clipType(c.op[1]), fillRule(c.op[2]), &r.closed, &r.open)
		}
		if !ok {
			r.err = "Execute returned false"
		}
	case "offset":
		co := clipper.NewClipperOffset(float(c.op[4]), float(c.op[5]), false, false)
		// Closed paths are united first, as wsi-annotations and openscope-qt do.
		subjects := c.subjects
		if c.op[3] == "polygon" && len(subjects) > 0 {
			cl := clipper.NewClipper64()
			cl.AddPaths(subjects, clipper.Subject, false)
			united, open := clipper.Paths64{}, clipper.Paths64{}
			cl.ExecuteOC(clipper.Union, clipper.NonZero, &united, &open)
			subjects = united
		}
		if len(subjects) > 0 {
			co.AddPaths(subjects, joinType(c.op[2]), endType(c.op[3]))
		}
		if len(c.opens) > 0 {
			co.AddPaths(c.opens, joinType(c.op[2]), endType(c.op[3]))
		}
		r.closed = clipper.Paths64{}
		co.Execute64(float(c.op[1]), &r.closed)
	case "simplify":
		if c.op[2] == "closed" {
			r.closed = clipper.SimplifyPaths64(c.subjects, float(c.op[1]), true)
		} else {
			r.open = clipper.SimplifyPaths64(c.opens, float(c.op[1]), false)
		}
	default:
		r.err = "unknown op " + c.op[0]
	}
	return r
}

func writePath(w *bufio.Writer, tag string, p clipper.Path64, depth int) {
	w.WriteString(tag)
	if depth >= 0 {
		w.WriteString(" " + strconv.Itoa(depth))
	}
	for _, q := range p {
		w.WriteString(" " + strconv.FormatInt(q.X, 10) + " " + strconv.FormatInt(q.Y, 10))
	}
	w.WriteString("\n")
}

func writeTree(w *bufio.Writer, node *clipper.PolyPathBase, depth int) {
	for _, child := range node.GetChildren() {
		writePath(w, "N", child.Polygon(), depth)
		writeTree(w, child, depth+1)
	}
}

func runCase(c *testCase, w *bufio.Writer) {
	w.WriteString("CASE " + c.name + "\n")
	times := make([]int64, 0, c.reps)
	var first result
	for i := 0; i < c.reps; i++ {
		t0 := time.Now()
		r := run(c)
		times = append(times, time.Since(t0).Nanoseconds())
		if i == 0 {
			first = r
		}
	}
	if first.err != "" {
		w.WriteString("ERR " + first.err + "\n")
	} else {
		for _, p := range first.closed {
			writePath(w, "P", p, -1)
		}
		for _, p := range first.open {
			writePath(w, "L", p, -1)
		}
		if first.tree != nil {
			writeTree(w, first.tree.PolyPathBase, 1)
		}
	}
	sort.Slice(times, func(a, b int) bool { return times[a] < times[b] })
	w.WriteString("TIME " + strconv.FormatInt(times[len(times)/2], 10) + "\nEND\n")
}

func main() {
	if len(os.Args) != 3 {
		fmt.Fprintln(os.Stderr, "usage: harness_go <cases.txt> <results.txt>")
		os.Exit(2)
	}
	in, err := os.Open(os.Args[1])
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(2)
	}
	defer in.Close()
	outFile, err := os.Create(os.Args[2])
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(2)
	}
	defer outFile.Close()
	w := bufio.NewWriterSize(outFile, 1<<20)
	defer w.Flush()

	sc := bufio.NewScanner(in)
	sc.Buffer(make([]byte, 1<<20), 1<<28)
	var c *testCase
	n := 0
	for sc.Scan() {
		f := strings.Fields(sc.Text())
		if len(f) == 0 {
			continue
		}
		switch f[0] {
		case "CASE":
			reps, err := strconv.Atoi(f[len(f)-1])
			if len(f) != 3 || err != nil || reps < 1 {
				fmt.Fprintln(os.Stderr, "bad CASE line:", sc.Text())
				os.Exit(2)
			}
			c = &testCase{name: f[1], reps: reps}
		case "OP":
			c.op = f[1:]
		case "S":
			c.subjects = append(c.subjects, readPath(f[1:]))
		case "O":
			c.opens = append(c.opens, readPath(f[1:]))
		case "C":
			c.clips = append(c.clips, readPath(f[1:]))
		case "END":
			runCase(c, w)
			n++
		}
	}
	if err := sc.Err(); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	fmt.Fprintf(os.Stderr, "go: %d cases\n", n)
}
