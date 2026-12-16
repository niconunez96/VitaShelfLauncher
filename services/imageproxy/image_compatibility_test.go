package main

import (
	"bytes"
	"encoding/hex"
	"fmt"
	"image"
	"image/color"
	"image/png"
	"io"
	"net/http"
	"net/http/httptest"
	"testing"
)

// Compare image contents, not the PNG encoder's choice of compression or chunks.
// Dimensions and every 16-bit RGBA channel are retained; error bodies stay exact.
func compatibilityBody(t *testing.T, response *httptest.ResponseRecorder) []byte {
	t.Helper()
	if response.Header().Get("Content-Type") != "image/png" {
		return response.Body.Bytes()
	}
	decoded, err := png.Decode(bytes.NewReader(response.Body.Bytes()))
	if err != nil {
		t.Fatalf("decode compatibility PNG: %v", err)
	}
	bounds := decoded.Bounds()
	var body bytes.Buffer
	fmt.Fprintf(&body, "png:%dx%d\n", bounds.Dx(), bounds.Dy())
	for y := bounds.Min.Y; y < bounds.Max.Y; y++ {
		for x := bounds.Min.X; x < bounds.Max.X; x++ {
			r, g, b, a := decoded.At(x, y).RGBA()
			for _, value := range []uint32{r, g, b, a} {
				body.WriteByte(byte(value >> 8))
				body.WriteByte(byte(value))
			}
		}
	}
	return body.Bytes()
}

func pngResponse(t *testing.T, source image.Image, level png.CompressionLevel) http.Handler {
	t.Helper()
	return http.HandlerFunc(func(writer http.ResponseWriter, request *http.Request) {
		writer.Header().Set("Content-Type", "image/png")
		encoder := png.Encoder{CompressionLevel: level}
		if err := encoder.Encode(writer, source); err != nil {
			t.Fatal(err)
		}
	})
}

func TestParityRecordIgnoresPNGEncoding(t *testing.T) {
	source := image.NewNRGBA64(image.Rect(0, 0, 2, 2))
	source.SetNRGBA64(0, 0, color.NRGBA64{R: 0x1234, G: 0x5678, B: 0x9abc, A: 0xffff})
	want := parityRecord(t, pngResponse(t, source, png.DefaultCompression), http.MethodGet, "/image", nil)
	for _, level := range []png.CompressionLevel{png.DefaultCompression, png.BestSpeed, png.BestCompression, png.NoCompression} {
		if got := parityRecord(t, pngResponse(t, source, level), http.MethodGet, "/image", nil); got != want {
			t.Errorf("compression level %d changed image compatibility record", level)
		}
	}
}

func TestParityRecordDetectsImageChanges(t *testing.T) {
	pixel := color.NRGBA64{R: 0x1234, G: 0x5678, B: 0x9abc, A: 0xffff}
	baseline := image.NewNRGBA64(image.Rect(0, 0, 1, 1))
	baseline.SetNRGBA64(0, 0, pixel)
	want := parityRecord(t, pngResponse(t, baseline, png.DefaultCompression), http.MethodGet, "/image", nil)
	for _, tt := range []struct {
		name  string
		pixel color.NRGBA64
		width int
	}{
		{name: "one channel bit", pixel: color.NRGBA64{R: pixel.R + 1, G: pixel.G, B: pixel.B, A: pixel.A}, width: 1},
		{name: "one alpha bit", pixel: color.NRGBA64{R: pixel.R, G: pixel.G, B: pixel.B, A: pixel.A - 1}, width: 1},
		{name: "dimensions", pixel: pixel, width: 2},
	} {
		t.Run(tt.name, func(t *testing.T) {
			changed := image.NewNRGBA64(image.Rect(0, 0, tt.width, 1))
			changed.SetNRGBA64(0, 0, tt.pixel)
			if got := parityRecord(t, pngResponse(t, changed, png.DefaultCompression), http.MethodGet, "/image", nil); got == want {
				t.Fatal("image change was lost from compatibility record")
			}
		})
	}
}

func TestParityRecordAcceptsEquivalentCloudPNG(t *testing.T) {
	// Captured from the failed cloud test; all 144 pixels match the local baseline.
	cloudPNG, err := hex.DecodeString("89504e470d0a1a0a0000000d494844520000000c0000000c0802000000d917cbb00000001b49444154789c62616348616460c08f5840042130aa88de8a000300014000b1d09966510000000049454e44ae426082")
	if err != nil {
		t.Fatal(err)
	}
	source, err := io.ReadAll(sourcePNG(t, 24, 12))
	if err != nil {
		t.Fatal(err)
	}
	const target = "/image?width=12&height=12"
	want := parityRecord(t, NewHandler(Config{}), http.MethodPost, target, source)
	cloud := http.HandlerFunc(func(writer http.ResponseWriter, request *http.Request) {
		writer.Header().Set("Content-Type", "image/png")
		writer.Header().Set("Cache-Control", "public, max-age=86400")
		_, _ = writer.Write(cloudPNG)
	})
	if got := parityRecord(t, cloud, http.MethodPost, target, source); got != want {
		t.Fatal("equivalent cloud PNG changed compatibility record")
	}
}
