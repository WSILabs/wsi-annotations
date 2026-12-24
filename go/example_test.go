package wsiannotations_test

import (
	"fmt"
	"log"
	"os"

	wsiannotations "github.com/wsilabs/wsi-annotations/go"
)

// The tiles of a slide that a class's annotations touch, with a margin: what wsitools'
// sparsify --mask keeps (docs/go.md).
func Example_tilesTouched() {
	data, err := os.ReadFile("../corpus/formats/aperio/CMU-1-Small-Region.one-of-each.xml")
	if err != nil {
		log.Fatal(err)
	}
	doc, err := wsiannotations.Read(data, nil)
	if err != nil {
		log.Fatal(err)
	}
	defer doc.Close()

	// Every area in the document, made valid, united, then grown by 50 px.
	var areas []*wsiannotations.Geometry
	for layer := 0; layer < doc.LayerCount(); layer++ {
		features, err := doc.Features(layer)
		if err != nil {
			log.Fatal(err)
		}
		for _, f := range features {
			g, err := f.Geometry()
			if err != nil {
				log.Fatal(err)
			}
			defer g.Close()
			if a, _ := g.Area(nil); a == 0 { // points and lines
				continue
			}
			valid, err := g.MakeValid()
			if err != nil {
				log.Fatal(err)
			}
			defer valid.Close()
			areas = append(areas, valid)
		}
	}
	mask, err := wsiannotations.Union(areas...)
	if err != nil {
		log.Fatal(err)
	}
	defer mask.Close()
	grown, err := mask.Offset(50, wsiannotations.JoinRound, 2, nil)
	if err != nil {
		log.Fatal(err)
	}
	defer grown.Close()

	// Which 512 px tiles of the 2220 × 2967 px slide it touches.
	touched, total := 0, 0
	for y := 0.0; y < 2967; y += 512 {
		for x := 0.0; x < 2220; x += 512 {
			tile, err := wsiannotations.Rect(x, y, x+512, y+512)
			if err != nil {
				log.Fatal(err)
			}
			hit, err := grown.Intersects(tile)
			tile.Close()
			if err != nil {
				log.Fatal(err)
			}
			total++
			if hit {
				touched++
			}
		}
	}
	fmt.Printf("%s: %d of %d tiles\n", doc.Format(), touched, total)
	// Output: aperio: 14 of 30 tiles
}
