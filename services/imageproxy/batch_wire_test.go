package main

import (
	"bytes"
	"encoding/binary"
	"hash/crc32"
	"image"
	"image/png"
	"io"
	"mime"
	"mime/multipart"
	"net/http/httptest"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

// Exercise the actual client framing against the service, including binary data
// that matches the old boundary and spans the boundary scanner's read buffer.
func TestBatchVitaBinaryBoundary(t *testing.T) {
	if _, err := exec.LookPath("cc"); err != nil {
		t.Skip("cross-language integration requires a host C compiler")
	}
	var encoded bytes.Buffer
	if err := png.Encode(&encoded, image.NewNRGBA(image.Rect(0, 0, 40, 20))); err != nil {
		t.Fatal(err)
	}
	payload := []byte("Comment\x00" + strings.Repeat("x", 4080) + "\r\n--vitashelf-batch-7d40a\r\n")
	chunk := make([]byte, len(payload)+12)
	binary.BigEndian.PutUint32(chunk, uint32(len(payload)))
	copy(chunk[4:], "tEXt")
	copy(chunk[8:], payload)
	binary.BigEndian.PutUint32(chunk[len(chunk)-4:], crc32.ChecksumIEEE(chunk[4:len(chunk)-4]))
	original := encoded.Bytes()
	source := append(append(append([]byte{}, original[:len(original)-12]...), chunk...), original[len(original)-12:]...)
	if _, err := png.Decode(bytes.NewReader(source)); err != nil {
		t.Fatal(err)
	}
	const driver = `
#include "image_batch_transport.h"
#include <assert.h>
#include <string.h>
static const char *source, *request, *type_path;
static void copy_file(const char *from, const char *to) {
    FILE *in=fopen(from,"rb"), *out=fopen(to,"wb");
    assert(in && out);
    int c;
    while ((c=fgetc(in))!=EOF) assert(fputc(c,out)!=EOF);
    assert(!ferror(in)); fclose(in); assert(!fclose(out));
}
static bool stage(const VpImageTransform *image,const char *path,void *context) {
    (void)image; (void)context; copy_file(source,path); return true;
}
static bool post(const char *url,const char *token,const char *type,
                 const char *upload,const char *response,VpBatchHttpResult *result,void *context) {
    (void)token; (void)response; (void)context;
    assert(strstr(url,"/v1/images/batch")); copy_file(upload,request);
    FILE *out=fopen(type_path,"wb"); assert(out);
    assert(fputs(type,out)>=0); assert(!fclose(out));
    result->status=500; return true;
}
int main(int argc,char **argv) {
    assert(argc==4); source=argv[1]; request=argv[2]; type_path=argv[3];
    VpImageTransform images[6];
    for (unsigned i=0;i<6;i++)
        images[i]=(VpImageTransform){"https://romm/source","",i%2?"background.png":"cover.png",i%2!=0,false};
    VpImageBatchTransport state={0}; VpImageBatchIO io={stage,post,NULL,NULL,NULL};
    vp_image_batch_run(images,6,"https://service/image",&state,&io);
    return 0;
}
`
	dir := t.TempDir()
	input, request, contentType := filepath.Join(dir, "source"), filepath.Join(dir, "upload"), filepath.Join(dir, "type")
	if err := os.WriteFile(input, source, 0600); err != nil {
		t.Fatal(err)
	}
	bin := filepath.Join(dir, "transport")
	cmd := exec.Command("cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
		"-I../../include", "-I../../src/vita", "-x", "c", "-",
		"../../src/core/image_batch.c", "../../src/core/vitashelflauncher.c",
		"../../src/vita/image_batch_transport.c", "-o", bin)
	cmd.Stdin = strings.NewReader(driver)
	if out, err := cmd.CombinedOutput(); err != nil {
		t.Fatalf("compile client: %s: %v", out, err)
	}
	cmd = exec.Command(bin, input, request, contentType)
	cmd.Dir = dir
	if out, err := cmd.CombinedOutput(); err != nil {
		t.Fatalf("frame upload: %s: %v", out, err)
	}
	body, err := os.ReadFile(request)
	if err != nil {
		t.Fatal(err)
	}
	ct, err := os.ReadFile(contentType)
	if err != nil {
		t.Fatal(err)
	}
	req := httptest.NewRequest("POST", "/v1/images/batch", bytes.NewReader(body))
	req.Header.Set("Content-Type", string(ct))
	w := httptest.NewRecorder()
	NewHandler(Config{}).ServeHTTP(w, req)
	if w.Code != 200 {
		t.Fatalf("valid PNG via Vita transport: got %d %q, want 200", w.Code, w.Body.String())
	}
	_, params, err := mime.ParseMediaType(w.Header().Get("Content-Type"))
	if err != nil {
		t.Fatal(err)
	}
	reader := multipart.NewReader(w.Body, params["boundary"])
	for i := 0; i < 6; i++ {
		part, err := reader.NextPart()
		if err != nil {
			t.Fatal(err)
		}
		if part.Header.Get("X-Image-Status") != "200" {
			t.Fatalf("result %d: %v", i, part.Header)
		}
		if _, err := png.Decode(part); err != nil {
			t.Fatalf("result %d: %v", i, err)
		}
	}
	if _, err := reader.NextPart(); err != io.EOF {
		t.Fatalf("unexpected trailing result: %v", err)
	}
}
