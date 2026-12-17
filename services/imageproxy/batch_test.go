package main

import (
	"bytes"
	"context"
	"fmt"
	"image"
	"image/color"
	"image/png"
	"io"
	"log"
	"mime"
	"mime/multipart"
	"net/http"
	"net/http/httptest"
	"net/textproto"
	"os"
	"strconv"
	"strings"
	"sync/atomic"
	"testing"
	"time"
)

type batchInput struct {
	id, width, height, mode string
	data                    []byte
	trim                    string
}

func batchRequest(t *testing.T, inputs []batchInput) *http.Request {
	t.Helper()
	var body bytes.Buffer
	w := multipart.NewWriter(&body)
	for _, in := range inputs {
		h := textproto.MIMEHeader{}
		h.Set("Content-Disposition", fmt.Sprintf(`form-data; name="%s"; filename="image"`, in.id))
		h.Set("Content-Type", "application/octet-stream")
		h.Set("X-Image-Width", in.width)
		h.Set("X-Image-Height", in.height)
		h.Set("X-Image-Mode", in.mode)
		if in.trim != "" {
			h.Set("X-Image-Trim", in.trim)
		}
		part, err := w.CreatePart(h)
		if err != nil {
			t.Fatal(err)
		}
		if _, err := part.Write(in.data); err != nil {
			t.Fatal(err)
		}
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	r := httptest.NewRequest(http.MethodPost, "/v1/images/batch", &body)
	r.Header.Set("Content-Type", w.FormDataContentType())
	return r
}

func validInputs(t *testing.T, count int) []batchInput {
	inputs := make([]batchInput, count)
	for i := range inputs {
		inputs[i] = batchInput{strconv.Itoa(i), "12", "12", "contain", sourcePNGBytes(t, 24, 12), ""}
	}
	return inputs
}

func checkBatch(t *testing.T, response *httptest.ResponseRecorder, inputs []batchInput, statuses []int) {
	t.Helper()
	if response.Code != 200 {
		t.Fatalf("status=%d body=%q", response.Code, response.Body.String())
	}
	media, params, err := mime.ParseMediaType(response.Header().Get("Content-Type"))
	if err != nil || media != "multipart/mixed" {
		t.Fatalf("content type=%q: %v", media, err)
	}
	r := multipart.NewReader(response.Body, params["boundary"])
	for i, in := range inputs {
		part, err := r.NextPart()
		if err != nil {
			t.Fatal(err)
		}
		data, err := io.ReadAll(part)
		if err != nil {
			t.Fatal(err)
		}
		if part.Header.Get("X-Image-ID") != in.id || part.Header.Get("X-Image-Status") != strconv.Itoa(statuses[i]) || part.Header.Get("Content-Length") != strconv.Itoa(len(data)) {
			t.Fatalf("unexpected part headers: %v, bytes=%d", part.Header, len(data))
		}
		if statuses[i] == 200 {
			if part.Header.Get("Content-Type") != "image/png" {
				t.Fatal(part.Header)
			}
			img, err := png.Decode(bytes.NewReader(data))
			if err != nil {
				t.Fatal(err)
			}
			if img.Bounds().Dx() != 12 || img.Bounds().Dy() != 6 {
				t.Fatalf("bounds=%v", img.Bounds())
			}
		} else if part.Header.Get("Content-Type") != "text/plain" || string(data) != "could not decode source image\n" {
			t.Fatalf("error part=%q headers=%v", data, part.Header)
		}
	}
	if _, err := r.NextPart(); err != io.EOF {
		t.Fatalf("trailing part: %v", err)
	}
}

func TestBatchResults(t *testing.T) {
	for _, count := range []int{1, 5, 6} {
		t.Run(strconv.Itoa(count), func(t *testing.T) {
			inputs := validInputs(t, count)
			statuses := make([]int, count)
			for i := range statuses {
				statuses[i] = 200
			}
			if count > 1 {
				inputs[1].data = []byte("not an image")
				statuses[1] = 422
			}
			if count == 1 {
				inputs[0].id = "5"
			}
			response := httptest.NewRecorder()
			NewHandler(Config{}).ServeHTTP(response, batchRequest(t, inputs))
			checkBatch(t, response, inputs, statuses)
		})
	}
}

func TestBatchTimingIsNumericAndDoesNotExposeRequestData(t *testing.T) {
	inputs := validInputs(t, 6)
	inputs[1].data = []byte("private-source-body")
	var logs bytes.Buffer
	h := NewHandler(Config{Logger: log.New(&logs, "", 0)})
	r := batchRequest(t, inputs)
	r.Header.Set("Authorization", "Bearer private-source-token")
	w := httptest.NewRecorder()
	h.ServeHTTP(w, r)
	checkBatch(t, w, inputs, []int{200, 422, 200, 200, 200, 200})
	var stage, process float64
	if n, err := fmt.Sscanf(w.Header().Get("Server-Timing"), "stage;dur=%f, process;dur=%f", &stage, &process); n != 2 || err != nil || stage < 0 || process < 0 {
		t.Fatalf("invalid timing header: %q", w.Header().Get("Server-Timing"))
	}
	text := logs.String()
	if strings.Count(text, "stage=transform request=") != 6 || strings.Count(text, "stage=request request=") != 1 {
		t.Fatalf("missing phase records: %s", text)
	}
	for _, field := range []string{"queue_ms=", "decode_ms=", "scale_ms=", "encode_ms=", "stage_ms=", "process_ms=", "write_ms=", "total_ms=", "complete=true"} {
		if !strings.Contains(text, field) {
			t.Errorf("missing %q", field)
		}
	}
	if strings.Contains(text, "private-") {
		t.Fatal("request data leaked to batch diagnostics")
	}
}

func TestBatchEnvelopeValidation(t *testing.T) {
	for _, scenario := range []string{"empty", "seven", "duplicate", "id", "width", "height", "zero", "signed", "mode", "mode-empty", "trim", "output-pixels", "truncated", "content-type", "source-limit", "aggregate-limit", "overhead"} {
		t.Run(scenario, func(t *testing.T) {
			inputs := validInputs(t, 1)
			config := Config{}
			want := 400
			switch scenario {
			case "empty":
				inputs = nil
			case "seven":
				inputs = validInputs(t, 7)
				want = 413
			case "duplicate":
				inputs = validInputs(t, 2)
				inputs[1].id = "0"
			case "id":
				inputs[0].id = "06"
			case "width":
				inputs[0].width = "1025"
			case "height":
				inputs[0].height = "missing"
			case "zero":
				inputs[0].width = "0"
			case "signed":
				inputs[0].width = "+12"
			case "mode":
				inputs[0].mode = "stretch"
			case "mode-empty":
				inputs[0].mode = ""
			case "trim":
				inputs[0].trim = "invalid"
			case "output-pixels":
				config.MaxOutputPixels = 143
			case "source-limit":
				config.MaxSourceBytes = 4
				want = 413
			case "aggregate-limit":
				config.MaxSourceBytes = 4096
				want = 413
			case "overhead":
				want = 413
			}
			r := batchRequest(t, inputs)
			if scenario == "truncated" {
				data, _ := io.ReadAll(r.Body)
				r.Body = io.NopCloser(bytes.NewReader(data[:len(data)-8]))
			}
			if scenario == "aggregate-limit" || scenario == "overhead" {
				data, _ := io.ReadAll(r.Body)
				r.Body = io.NopCloser(bytes.NewReader(append(data, bytes.Repeat([]byte("x"), 100<<10)...)))
			}
			if scenario == "content-type" {
				r.Header.Set("Content-Type", "application/json")
			}
			clock := newMutableClock()
			config.Key, config.KeyID, config.Clock = testKey, testKeyID, clock.Now
			config.Limits = generousLimits()
			config.Limits.ImagePerInstallationBurst = 1
			config.Limits.ImagePerIPBurst = 1
			h := NewHandler(config)
			token := handshake(t, h, "invalid-batch")
			r.Header.Set("Authorization", "Bearer "+token)
			response := httptest.NewRecorder()
			h.ServeHTTP(response, r)
			if response.Code != want || response.Body.String() != "invalid batch envelope\n" {
				t.Fatalf("status=%d want=%d body=%q", response.Code, want, response.Body.String())
			}
			// Every rejected envelope leaves its image tokens untouched.
			probe := func() *httptest.ResponseRecorder {
				request := httptest.NewRequest(http.MethodPost, "/image?width=1&height=1", bytes.NewReader([]byte("x")))
				request.Header.Set("Authorization", "Bearer "+token)
				response := httptest.NewRecorder()
				h.ServeHTTP(response, request)
				return response
			}
			first, second := probe(), probe()
			if first.Code != 422 || first.Body.String() != "could not decode source image\n" || second.Code != 429 {
				t.Fatalf("quota changed on rejection: first=%d %q second=%d", first.Code, first.Body.String(), second.Code)
			}
		})
	}
}

func TestBatchAuthenticationBeforeBody(t *testing.T) {
	h := newPublicHandler(nil, generousLimits(), nil)
	body := &countingBody{reader: bytes.NewReader([]byte("invalid"))}
	r := httptest.NewRequest(http.MethodPost, "/v1/images/batch", body)
	w := httptest.NewRecorder()
	h.ServeHTTP(w, r)
	if w.Code != 401 || w.Body.String() != "unauthorized\n" || body.readCount() != 0 {
		t.Fatalf("status=%d body=%q reads=%d", w.Code, w.Body.String(), body.readCount())
	}
}

func TestBatchQuotaReservationIsAtomic(t *testing.T) {
	for _, bucket := range []string{"installation", "ip"} {
		t.Run(bucket, func(t *testing.T) {
			clock := newMutableClock()
			limits := generousLimits()
			if bucket == "installation" {
				limits.ImagePerInstallationBurst = 2
			} else {
				limits.ImagePerIPBurst = 2
			}
			h := newPublicHandler(clock.Now, limits, nil)
			token := handshake(t, h, "batch-test")
			for i := 0; i < 2; i++ {
				r := batchRequest(t, validInputs(t, 3))
				r.Header.Set("Authorization", "Bearer "+token)
				w := httptest.NewRecorder()
				h.ServeHTTP(w, r)
				if w.Code != 429 || w.Body.String() != "rate limit exceeded\n" {
					t.Fatalf("status=%d body=%q", w.Code, w.Body.String())
				}
				retryAfterSeconds(t, w)
			}
			inputs := validInputs(t, 2)
			inputs[1].data = []byte("not an image")
			r := batchRequest(t, inputs)
			r.Header.Set("Authorization", "Bearer "+token)
			w := httptest.NewRecorder()
			h.ServeHTTP(w, r)
			checkBatch(t, w, inputs, []int{200, 422})
			w = postImage(h, token, sourcePNG(t, 12, 12))
			if w.Code != 429 {
				t.Fatalf("raw quota status=%d", w.Code)
			}
		})
	}
}

func TestBatchCancelledBeforeProcessing(t *testing.T) {
	r := batchRequest(t, validInputs(t, 6))
	ctx, cancel := context.WithCancel(r.Context())
	cancel()
	w := httptest.NewRecorder()
	NewHandler(Config{}).ServeHTTP(w, r.WithContext(ctx))
	if w.Body.Len() != 0 {
		t.Fatalf("cancelled body=%q", w.Body.String())
	}
}

func TestSharedTransformGateAndCancellation(t *testing.T) {
	// Three raw requests occupy every transform slot even in local mode.
	// Batch staging must still finish, then cancel without starting a decoder.
	dir := t.TempDir()
	t.Setenv("TMPDIR", dir)
	h := NewHandler(Config{})
	bodies := make([]*gatedBody, 3)
	done := make(chan struct{}, 3)
	for i := range bodies {
		bodies[i] = newGatedBody()
		r := httptest.NewRequest(http.MethodPost, "/image?width=12&height=12", bodies[i])
		go func() {
			h.ServeHTTP(httptest.NewRecorder(), r)
			done <- struct{}{}
		}()
		select {
		case <-bodies[i].started:
		case <-time.After(5 * time.Second):
			t.Fatal("raw transform did not start")
		}
	}
	defer func() {
		for _, body := range bodies {
			close(body.release)
		}
		for range bodies {
			<-done
		}
	}()
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	blocked := &countingBody{reader: bytes.NewReader(sourcePNGBytes(t, 12, 12))}
	r := httptest.NewRequest(http.MethodPost, "/image?width=12&height=12", blocked).WithContext(ctx)
	w := httptest.NewRecorder()
	rawDone := make(chan struct{})
	go func() {
		h.ServeHTTP(w, r)
		close(rawDone)
	}()
	batch := batchRequest(t, validInputs(t, 6)).WithContext(ctx)
	batchDone := make(chan struct{})
	batchResponse := httptest.NewRecorder()
	go func() {
		h.ServeHTTP(batchResponse, batch)
		close(batchDone)
	}()
	// Observe completed staging through its files, not private limiter state.
	deadline := time.Now().Add(5 * time.Second)
	for {
		entries, err := os.ReadDir(dir)
		if err != nil {
			t.Fatal(err)
		}
		if len(entries) == 1 {
			files, err := os.ReadDir(dir + "/" + entries[0].Name())
			if err != nil {
				t.Fatal(err)
			}
			if len(files) == 6 {
				break
			}
		}
		if time.Now().After(deadline) {
			t.Fatal("batch did not stage while transforms were occupied")
		}
		time.Sleep(time.Millisecond)
	}
	cancel()
	for _, finished := range []chan struct{}{rawDone, batchDone} {
		select {
		case <-finished:
		case <-time.After(5 * time.Second):
			t.Fatal("cancelled transform wait did not exit")
		}
	}
	if blocked.readCount() != 0 || w.Body.Len() != 0 || batchResponse.Body.Len() != 0 {
		t.Fatalf("cancelled work read or responded: reads=%d raw=%d batch=%d", blocked.readCount(), w.Body.Len(), batchResponse.Body.Len())
	}
	entries, err := os.ReadDir(dir)
	if err != nil || len(entries) != 0 {
		t.Fatalf("staging cleanup: entries=%v err=%v", entries, err)
	}
}

func TestBatchCleansStagingOnAllOutcomes(t *testing.T) {
	dir := t.TempDir()
	t.Setenv("TMPDIR", dir)
	for _, malformed := range []bool{false, true} {
		inputs := validInputs(t, 2)
		if malformed {
			inputs[1].id = "0"
		}
		w := httptest.NewRecorder()
		NewHandler(Config{}).ServeHTTP(w, batchRequest(t, inputs))
		entries, err := os.ReadDir(dir)
		if err != nil || len(entries) != 0 {
			t.Fatalf("cleanup: entries=%v err=%v", entries, err)
		}
	}
}

func TestBatchTransformOptionsMatchRaw(t *testing.T) {
	for _, scenario := range []string{"cover", "contain", "alpha", "pixel-limit", "max-dimensions"} {
		t.Run(scenario, func(t *testing.T) {
			inputs := validInputs(t, 1)
			config := Config{}
			switch scenario {
			case "cover":
				inputs[0].mode = "cover"
			case "alpha":
				inputs[0].trim = "alpha"
			case "pixel-limit":
				config.MaxPixels = 8
			case "max-dimensions":
				inputs[0].width, inputs[0].height = "1024", "1024"
			}
			h := NewHandler(config)
			rawRequest := httptest.NewRequest(http.MethodPost, "/image?width="+inputs[0].width+"&height="+inputs[0].height+"&mode="+inputs[0].mode+"&trim="+inputs[0].trim, bytes.NewReader(inputs[0].data))
			raw := httptest.NewRecorder()
			h.ServeHTTP(raw, rawRequest)
			batch := httptest.NewRecorder()
			h.ServeHTTP(batch, batchRequest(t, inputs))
			if batch.Code != 200 {
				t.Fatalf("batch status=%d body=%q", batch.Code, batch.Body.String())
			}
			_, params, err := mime.ParseMediaType(batch.Header().Get("Content-Type"))
			if err != nil {
				t.Fatal(err)
			}
			reader := multipart.NewReader(batch.Body, params["boundary"])
			part, err := reader.NextPart()
			if err != nil {
				t.Fatal(err)
			}
			data, err := io.ReadAll(part)
			if err != nil {
				t.Fatal(err)
			}
			if part.Header.Get("X-Image-Status") != strconv.Itoa(raw.Code) || !bytes.Equal(data, raw.Body.Bytes()) || len(data) > 4<<20 {
				t.Fatalf("raw/batch mismatch: raw=%d part=%v bytes=%d", raw.Code, part.Header, len(data))
			}
			if _, err := reader.NextPart(); err != io.EOF {
				t.Fatalf("unexpected extra result: %v", err)
			}
		})
	}
}

type deadlineRecorder struct {
	*httptest.ResponseRecorder
	read, write time.Time
}

func (w *deadlineRecorder) SetReadDeadline(deadline time.Time) error {
	w.read = deadline
	return nil
}

func (w *deadlineRecorder) SetWriteDeadline(deadline time.Time) error {
	w.write = deadline
	return nil
}

func TestImageRequestsUseFiniteExtendedDeadlinesOnlyAfterAdmission(t *testing.T) {
	for _, scenario := range []string{"local-batch", "unauthorized-batch", "raw", "unauthorized-raw", "invalid-raw"} {
		t.Run(scenario, func(t *testing.T) {
			w := &deadlineRecorder{ResponseRecorder: httptest.NewRecorder()}
			r := batchRequest(t, validInputs(t, 1))
			h := NewHandler(Config{})
			if scenario == "unauthorized-batch" || scenario == "unauthorized-raw" {
				h = newPublicHandler(nil, generousLimits(), nil)
			}
			if scenario == "raw" || scenario == "unauthorized-raw" || scenario == "invalid-raw" {
				r = httptest.NewRequest(http.MethodPost, "/image?width=12&height=12", sourcePNG(t, 24, 12))
			}
			if scenario == "invalid-raw" {
				r.URL.RawQuery = "width=0&height=12"
			}
			before := time.Now()
			h.ServeHTTP(w, r)
			after := time.Now()
			if scenario != "local-batch" && scenario != "raw" {
				if !w.read.IsZero() || !w.write.IsZero() {
					t.Fatal("deadlines changed before authentication or option validation")
				}
				return
			}
			if w.read.Before(before.Add(120*time.Second)) || w.read.After(after.Add(120*time.Second)) || w.write.Before(before.Add(180*time.Second)) || w.write.After(after.Add(180*time.Second)) {
				t.Fatalf("unbounded or incorrect batch deadlines: read=%s write=%s", w.read, w.write)
			}
		})
	}
}

var testDecoderID atomic.Uint64

func TestBatchAndRawShareThreeActiveDecoders(t *testing.T) {
	started := make(chan struct{}, 7)
	release := make(chan struct{})
	defer close(release)
	var active, peak atomic.Int32
	magic := fmt.Sprintf("batch-gate-%020d", testDecoderID.Add(1))
	image.RegisterFormat(magic, magic, func(io.Reader) (image.Image, error) {
		n := active.Add(1)
		for old := peak.Load(); n > old; old = peak.Load() {
			if peak.CompareAndSwap(old, n) {
				break
			}
		}
		started <- struct{}{}
		<-release
		active.Add(-1)
		return image.NewNRGBA(image.Rect(0, 0, 2, 1)), nil
	}, func(io.Reader) (image.Config, error) {
		return image.Config{ColorModel: color.NRGBAModel, Width: 2, Height: 1}, nil
	})
	h := NewHandler(Config{})
	inputs := validInputs(t, 6)
	for i := range inputs {
		inputs[i].data = []byte(magic)
	}
	r := batchRequest(t, inputs)
	w := httptest.NewRecorder()
	done := make(chan struct{})
	go func() {
		h.ServeHTTP(w, r)
		close(done)
	}()
	awaitStart := func() {
		t.Helper()
		select {
		case <-started:
		case <-time.After(5 * time.Second):
			t.Fatal("parallel decoder did not start")
		}
	}
	for i := 0; i < 3; i++ {
		awaitStart()
	}
	raw := httptest.NewRequest(http.MethodPost, "/image?width=12&height=12", bytes.NewReader([]byte(magic)))
	rawResponse := httptest.NewRecorder()
	rawDone := make(chan struct{})
	go func() {
		h.ServeHTTP(rawResponse, raw)
		close(rawDone)
	}()
	for i := 0; i < 4; i++ {
		release <- struct{}{}
		awaitStart()
	}
	for i := 0; i < 3; i++ {
		release <- struct{}{}
	}
	<-done
	<-rawDone
	if peak.Load() != 3 || active.Load() != 0 || rawResponse.Code != 200 {
		t.Fatalf("peak=%d active=%d raw=%d", peak.Load(), active.Load(), rawResponse.Code)
	}
	checkBatch(t, w, inputs, []int{200, 200, 200, 200, 200, 200})
}
