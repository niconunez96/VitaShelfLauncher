package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"fmt"
	"image"
	"image/color"
	"image/png"
	"net/http"
	"net/http/httptest"
	"sort"
	"strings"
	"testing"
)

// Derived from the original baseline with PNG bodies normalized to decoded pixels.
const baselineLocalParityDigest = "4578e326e9f9e5fc6b60a12720b33e5e2cbd69cbd32103c13b117d112445caa1"

func paritySourcePNG(t *testing.T) []byte {
	t.Helper()
	source := image.NewRGBA(image.Rect(0, 0, 24, 18))
	for x := 0; x < 24; x++ {
		for y := 0; y < 18; y++ {
			source.Set(x, y, color.RGBA{R: uint8(x * 7), G: uint8(y * 9), B: 120, A: 255})
		}
	}
	var contents bytes.Buffer
	if err := png.Encode(&contents, source); err != nil {
		t.Fatal(err)
	}
	return contents.Bytes()
}

func parityRecord(t *testing.T, handler http.Handler, method, target string, body []byte) string {
	t.Helper()
	request := httptest.NewRequest(method, target, bytes.NewReader(body))
	response := httptest.NewRecorder()
	handler.ServeHTTP(response, request)
	keys := make([]string, 0, len(response.Header()))
	for key := range response.Header() {
		keys = append(keys, key)
	}
	sort.Strings(keys)
	var out strings.Builder
	fmt.Fprintf(&out, "%s %s -> %d\n", method, target, response.Code)
	for _, key := range keys {
		fmt.Fprintf(&out, "%s: %s\n", key, strings.Join(response.Header().Values(key), ","))
	}
	canonical := compatibilityBody(t, response)
	fmt.Fprintf(&out, "body[%d]: %x\n", len(canonical), canonical)
	return out.String()
}

func TestVerifyLocalModeParityDigest(t *testing.T) {
	handler := NewHandler(Config{})
	png := paritySourcePNG(t)
	cases := []struct {
		method, target string
		body           []byte
	}{
		{http.MethodGet, "/", nil},
		{http.MethodGet, "/health", nil},
		{http.MethodGet, "/v1/challenge", nil},
		{http.MethodPost, "/notfound", nil},
		{http.MethodPost, "/image?width=16&height=16", png},
		{http.MethodPost, "/image?width=16&height=16&mode=contain", png},
		{http.MethodPost, "/image?width=0&height=16", png},
		{http.MethodPost, "/image?width=16&height=16&mode=stretch", png},
		{http.MethodPost, "/image?width=16&height=16&trim=bad", png},
		{http.MethodPost, "/image?width=16&height=16", []byte("not a png")},
		{http.MethodGet, "/image?width=16&height=16", nil},
	}
	var all strings.Builder
	for _, test := range cases {
		all.WriteString(parityRecord(t, handler, test.method, test.target, test.body))
	}
	digest := sha256.Sum256([]byte(all.String()))
	got := hex.EncodeToString(digest[:])
	if got != baselineLocalParityDigest {
		t.Fatalf("local-mode parity digest changed: got %s want %s", got, baselineLocalParityDigest)
	}
}
