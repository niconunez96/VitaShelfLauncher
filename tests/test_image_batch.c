#include "image_batch.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static FILE *response(const char *tail) {
    FILE *f = tmpfile();
    assert(f);
    fputs("--b\r\nX-Image-ID: 1\r\nX-Image-Status: 429\r\nRetry-After: 2\r\nContent-Type: text/plain\r\nContent-Length: 3\r\n\r\nerr\r\n", f);
    fputs("--b\r\nX-Image-ID: 0\r\nX-Image-Status: 200\r\nContent-Type: image/png\r\nContent-Length: 8\r\n\r\n", f);
    fwrite("\211PNG\r\n\032\n", 1, 8, f);
    fputs(tail, f); rewind(f); return f;
}
int main(void) {
    char url[128], boundary[80];
    VpImageBatchResult results[6];
    FILE *f, *input = tmpfile(), *request = tmpfile();
    VpImageBatchFile files[6] = {{input, 256, 320, false}};
    char body[1024]; size_t n;
    assert(vp_image_batch_endpoint("https://host/prefix/image", url, sizeof(url)));
    assert(!strcmp(url, "https://host/prefix/v1/images/batch"));
    assert(!vp_image_batch_endpoint("https://host/other", url, sizeof(url)));
    assert(vp_image_batch_boundary("multipart/mixed; boundary=\"b\"", boundary, sizeof(boundary)));
    assert(!strcmp(boundary,"b"));
    assert(!vp_image_batch_boundary("image/png; boundary=b", boundary, sizeof(boundary)));
    assert(input && request);
    fwrite("a\0b",1,3,input); rewind(input);
    assert(vp_image_batch_write(request,"b",files,1));
    rewind(request); n=fread(body,1,sizeof(body),request);
    assert(n>3 && memcmp(body,"--b\r\nContent-Disposition: form-data; name=\"0\"; filename=\"image\"\r\n",strlen("--b\r\nContent-Disposition: form-data; name=\"0\"; filename=\"image\"\r\n"))==0);
    assert(!vp_image_batch_write(request,"b",files,0));
    assert(!vp_image_batch_write(request,"b",files,7));
    for (size_t i=1;i<6;i++) files[i]=files[0];
    assert(vp_image_batch_write(request,"b",files,6));
    fclose(request); fclose(input);
    f=response("\r\n--b--\r\n");
    assert(vp_image_batch_parse(f,"b",2,results));
    assert(results[0].status==200 && results[0].length==8);
    assert(results[1].status==429 && !strcmp(results[1].retry_after,"2"));
    assert(fseek(f,results[0].offset,SEEK_SET)==0 && fgetc(f)==137); fclose(f);
    f=response("\r\n--b"); assert(!vp_image_batch_parse(f,"b",2,results)); fclose(f);
    f=response("\r\n--b--\r\n"); assert(!vp_image_batch_parse(f,"b",3,results)); fclose(f);
    f=response("\r\n--b--\r\nextra"); assert(!vp_image_batch_parse(f,"b",2,results)); fclose(f);
    f=tmpfile(); assert(f);
    fputs("--b\r\nX-Image-ID: 0\r\nX-Image-ID: 0\r\nX-Image-Status: 200\r\nContent-Type: image/png\r\nContent-Length: 0\r\n\r\n\r\n--b--\r\n",f);
    rewind(f); assert(!vp_image_batch_parse(f,"b",1,results)); fclose(f);
    f=tmpfile(); assert(f);
    fputs("--b\r\nX-Image-ID: 0\r\nX-Image-Status: 200\r\nContent-Type: image/png\r\nContent-Length: 4194305\r\n\r\n",f);
    rewind(f); assert(!vp_image_batch_parse(f,"b",1,results)); fclose(f);
    f=tmpfile(); assert(f);
    fputs("--b\r\nX-Image-ID: 6\r\nX-Image-Status: 400\r\nContent-Type: text/plain\r\nContent-Length: 0\r\n\r\n\r\n--b--\r\n",f);
    rewind(f); assert(!vp_image_batch_parse(f,"b",1,results)); fclose(f);
    puts("Image batch framing, binary offsets and strict complete response validation: PASS");
}
