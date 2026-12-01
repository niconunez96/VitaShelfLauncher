package main

import (
	"bytes"
	"context"
	"errors"
	"image/png"
	"io"
	"mime"
	"mime/multipart"
	"net/http"
	"net/textproto"
	"net/url"
	"os"
	"strconv"
	"sync"
	"time"
)

const (
	maxBatchImages = 6
	maxBatchPNG    = 4 << 20
	batchOverhead  = 64 << 10
)

type stagedImage struct {
	id, path, mode, trim string
	width, height        int
	size                 int64
}

type batchResult struct {
	status int
	data   []byte
}

// A context-aware reader stops staging between reads; server read deadlines bound
// a blocked socket read. Never start a new transform after cancellation.
type contextReader struct {
	ctx    context.Context
	reader io.Reader
}

func (r contextReader) Read(p []byte) (int, error) {
	if err := r.ctx.Err(); err != nil {
		return 0, err
	}
	return r.reader.Read(p)
}

type countedReader struct {
	reader io.Reader
	bytes  int64
}

func (r *countedReader) Read(p []byte) (int, error) {
	n, err := r.reader.Read(p)
	r.bytes += int64(n)
	return n, err
}

func (service *handler) handleBatch(w http.ResponseWriter, r *http.Request) {
	installation := ""
	if service.auth != nil {
		var ok bool
		installation, ok = service.auth.authenticate(r.Header.Get("Authorization"))
		if !ok {
			http.Error(w, "unauthorized", http.StatusUnauthorized)
			return
		}
		release, ok := service.limiter.acquire(installation)
		if !ok {
			writeRateLimit(w, time.Second)
			return
		}
		defer release()
	}
	if r.Context().Err() != nil {
		return
	}
	// Keep raw requests on their existing deadlines. Only admitted batch
	// requests get a longer, still finite upload/response budget. Test or
	// middleware writers may not support deadlines; server defaults still apply.
	controller := http.NewResponseController(w)
	_ = controller.SetReadDeadline(time.Now().Add(120 * time.Second))
	_ = controller.SetWriteDeadline(time.Now().Add(180 * time.Second))
	media, params, err := mime.ParseMediaType(r.Header.Get("Content-Type"))
	if err != nil || media != "multipart/form-data" || params["boundary"] == "" {
		http.Error(w, "invalid batch envelope", http.StatusBadRequest)
		return
	}
	dir, err := os.MkdirTemp("", "imageproxy-batch-")
	if err != nil {
		http.Error(w, "could not stage images", http.StatusInternalServerError)
		return
	}
	defer os.RemoveAll(dir)
	body := http.MaxBytesReader(w, r.Body, maxBatchImages*service.maxSourceBytes+batchOverhead)
	counted := &countedReader{reader: contextReader{r.Context(), body}}
	reader := multipart.NewReader(counted, params["boundary"])
	images, err := service.stageBatch(reader, dir)
	if r.Context().Err() != nil {
		return
	}
	if err != nil {
		status := http.StatusBadRequest
		var limit *http.MaxBytesError
		if errors.Is(err, errSourceTooLarge) || errors.As(err, &limit) {
			status = http.StatusRequestEntityTooLarge
		}
		http.Error(w, "invalid batch envelope", status)
		return
	}
	// Consume the epilogue too, enforcing the aggregate bound even after a valid
	// closing boundary. Staging validates the complete envelope before quota use.
	if _, err := io.Copy(io.Discard, counted); err != nil {
		if r.Context().Err() == nil {
			http.Error(w, "invalid batch envelope", http.StatusRequestEntityTooLarge)
		}
		return
	}
	var sourceBytes int64
	for _, in := range images {
		sourceBytes += in.size
	}
	if counted.bytes-sourceBytes > batchOverhead {
		http.Error(w, "invalid batch envelope", 413)
		return
	}
	if r.Context().Err() != nil {
		return
	}
	if service.limiter != nil {
		if ok, retry := service.limiter.allowBatch(installation, clientIP(r), len(images)); !ok {
			writeRateLimit(w, retry)
			return
		}
	}
	results := make([]batchResult, len(images))
	jobs := make(chan int)
	var workers sync.WaitGroup
	for worker := 0; worker < min(3, len(images)); worker++ {
		workers.Go(func() {
			for index := range jobs {
				if !service.acquireTransform(r.Context()) {
					return
				}
				results[index] = service.transformStaged(r.Context(), images[index])
				service.releaseTransform()
			}
		})
	}
dispatch:
	for index := range images {
		select {
		case <-r.Context().Done():
			break dispatch
		case jobs <- index:
		}
	}
	close(jobs)
	workers.Wait()
	if r.Context().Err() != nil {
		return
	}
	output := multipart.NewWriter(w)
	w.Header().Set("Content-Type", "multipart/mixed; boundary="+output.Boundary())
	w.Header().Set("Cache-Control", service.cacheControl)
	for index, result := range results {
		if r.Context().Err() != nil {
			return
		}
		h := textproto.MIMEHeader{}
		h.Set("X-Image-ID", images[index].id)
		h.Set("X-Image-Status", strconv.Itoa(result.status))
		h.Set("Content-Length", strconv.Itoa(len(result.data)))
		contentType := "text/plain"
		if result.status == http.StatusOK {
			contentType = "image/png"
		}
		h.Set("Content-Type", contentType)
		part, err := output.CreatePart(h)
		if err != nil {
			return
		}
		if _, err := part.Write(result.data); err != nil {
			return
		}
	}
	_ = output.Close()
}

func (service *handler) stageBatch(reader *multipart.Reader, dir string) ([]stagedImage, error) {
	var images []stagedImage
	seen := map[string]bool{}
	for {
		part, err := reader.NextRawPart()
		if err == io.EOF {
			break
		}
		if err != nil {
			return nil, err
		}
		id := part.FormName()
		if len(images) == maxBatchImages {
			return nil, errSourceTooLarge
		}
		if len(id) != 1 || id[0] < '0' || id[0] > '5' || seen[id] || part.FileName() != "image" || part.Header.Get("Content-Type") != "application/octet-stream" || part.Header.Get("Content-Transfer-Encoding") != "" {
			return nil, errors.New("invalid image part")
		}
		seen[id] = true
		width, height := part.Header.Get("X-Image-Width"), part.Header.Get("X-Image-Height")
		for _, dimension := range []string{width, height} {
			if dimension == "" {
				return nil, errors.New("missing dimension")
			}
			for _, c := range dimension {
				if c < '0' || c > '9' {
					return nil, errors.New("invalid dimension")
				}
			}
		}
		r := &http.Request{URL: &url.URL{RawQuery: url.Values{"width": {width}, "height": {height}}.Encode()}}
		w, h, err := parseDimensions(r)
		mode, trim := part.Header.Get("X-Image-Mode"), part.Header.Get("X-Image-Trim")
		if err != nil || w*h > service.maxOutputPixels || (mode != "contain" && mode != "cover") || (trim != "" && trim != "alpha") {
			return nil, errors.New("invalid image options")
		}
		file, err := os.CreateTemp(dir, "source-")
		if err != nil {
			return nil, err
		}
		n, copyErr := io.Copy(file, io.LimitReader(part, service.maxSourceBytes+1))
		closeErr := file.Close()
		if n > service.maxSourceBytes {
			return nil, errSourceTooLarge
		}
		if copyErr != nil {
			return nil, copyErr
		}
		if closeErr != nil {
			return nil, closeErr
		}
		images = append(images, stagedImage{id, file.Name(), mode, trim, w, h, n})
	}
	if len(images) == 0 {
		return nil, errors.New("empty batch")
	}
	return images, nil
}

type boundedPNG struct{ bytes.Buffer }

func (b *boundedPNG) Write(p []byte) (int, error) {
	if len(p) > maxBatchPNG-b.Len() {
		return 0, errors.New("encoded image is too large")
	}
	return b.Buffer.Write(p)
}

func (service *handler) transformStaged(ctx context.Context, in stagedImage) batchResult {
	failure := batchResult{422, []byte("could not decode source image\n")}
	if ctx.Err() != nil {
		return failure
	}
	file, err := os.Open(in.path)
	if err != nil {
		return batchResult{500, []byte("could not read staged image\n")}
	}
	source, err := service.decodeImage(contextReader{ctx, file})
	_ = file.Close()
	if err != nil {
		if errors.Is(err, errSourceTooLarge) || errors.Is(err, errTooManyPixels) {
			failure.data = []byte(err.Error() + "\n")
		}
		return failure
	}
	if ctx.Err() != nil {
		return failure
	}
	if in.trim == "alpha" {
		source = trimTransparent(source)
	}
	if in.mode == "contain" {
		source = containAndScale(source, in.width, in.height)
	} else {
		source = centerCropAndScale(source, in.width, in.height)
	}
	if ctx.Err() != nil {
		return failure
	}
	output := boundedPNG{*bytes.NewBuffer(make([]byte, 0, maxBatchPNG))}
	if err := png.Encode(&output, source); err != nil {
		return batchResult{500, []byte("could not encode image\n")}
	}
	return batchResult{200, output.Bytes()}
}
