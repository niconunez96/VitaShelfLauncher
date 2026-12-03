#include "image_batch.h"
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static bool valid_boundary(const char *s) {
    size_t n = 0;
    if (!s) return false;
    for (; *s; s++, n++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
              (*s >= '0' && *s <= '9') || strchr("'()+_,-./:=?", *s))) return false;
    return n > 0 && n <= 70;
}
bool vp_image_batch_endpoint(const char *single, char *out, size_t capacity) {
    size_t n;
    if (!single || !out || !(n = strlen(single)) || n < 6 ||
        strcmp(single + n - 6, "/image") || strchr(single, '?') || strchr(single, '#')) return false;
    return snprintf(out, capacity, "%.*s/v1/images/batch", (int)(n - 6), single) < (int)capacity;
}
bool vp_image_batch_boundary(const char *type, char *out, size_t capacity) {
    const char *p; size_t n;
    if (!type || !out || strncasecmp(type,"multipart/mixed;",16)) return false;
    p = type + 16;
    while (*p == ' ' || *p == '\t') p++;
    if (strncasecmp(p,"boundary=",9)) return false;
    p += 9;
    if (*p == '"') { p++; n = strcspn(p,"\""); if (p[n] != '"' || p[n+1]) return false; }
    else n = strlen(p);
    if (n >= capacity) return false;
    memcpy(out,p,n); out[n]=0;
    return valid_boundary(out);
}
static int source_contains(FILE *file, const char *marker) {
    unsigned char buffer[4096+80];
    size_t length=strlen(marker), carry=0, n, total=0;
    if (fseek(file,0,SEEK_SET)) return -1;
    while ((n=fread(buffer+carry,1,4096,file))) {
        size_t used=carry+n;
        total+=n;
        if (total>VP_IMAGE_BATCH_SOURCE_MAX) return -1;
        for (size_t i=0;i+length<=used;i++)
            if (!memcmp(buffer+i,marker,length)) return 1;
        carry=used<length-1?used:length-1;
        memmove(buffer,buffer+used-carry,carry);
    }
    return ferror(file)?-1:0;
}
bool vp_image_batch_select_boundary(VpImageBatchFile *files, size_t count, char *out, size_t capacity) {
    uint64_t hash=UINT64_C(14695981039346656037);
    unsigned char buffer[4096];
    if (!files || !count || count>VP_IMAGE_BATCH_MAX || !out || !capacity) return false;
    /* Content-derived candidates avoid predictable collisions without depending
     * on platform randomness. Scan each candidate too: a hash is not a proof
     * that its delimiter is absent from the binary upload. */
    for (size_t i=0;i<count;i++) {
        size_t n,total=0;
        if (!files[i].file || fseek(files[i].file,0,SEEK_SET)) return false;
        while ((n=fread(buffer,1,sizeof(buffer),files[i].file))) {
            total+=n;
            if (total>VP_IMAGE_BATCH_SOURCE_MAX) return false;
            for (size_t j=0;j<n;j++) { hash^=buffer[j]; hash*=UINT64_C(1099511628211); }
        }
        if (!total || ferror(files[i].file)) return false;
    }
    for (unsigned attempt=0;attempt<32;attempt++,hash++) {
        char marker[80]; bool collision=false;
        int n=snprintf(out,capacity,"vitashelf-%016llx",(unsigned long long)hash);
        if (n<0 || (size_t)n>=capacity) return false;
        (void)snprintf(marker,sizeof(marker),"--%s",out);
        for (size_t i=0;i<count;i++) {
            int found=source_contains(files[i].file,marker);
            if (found<0) return false;
            if (found) { collision=true; break; }
        }
        if (!collision) return true;
    }
    return false;
}
bool vp_image_batch_write(FILE *out, const char *boundary, VpImageBatchFile *files, size_t count) {
    unsigned char buffer[4096];
    if (!out || !files || !valid_boundary(boundary) || !count || count > VP_IMAGE_BATCH_MAX) return false;
    for (size_t i=0;i<count;i++) {
        size_t n, total=0;
        if (!files[i].file || !files[i].width || !files[i].height ||
            fseek(files[i].file,0,SEEK_SET)) return false;
        /* Vita newlib does not support the size_t printf modifier. The index
         * is bounded by VP_IMAGE_BATCH_MAX, so unsigned is sufficient. */
        if (fprintf(out,"--%s\r\nContent-Disposition: form-data; name=\"%u\"; filename=\"image\"\r\n"
                        "Content-Type: application/octet-stream\r\nX-Image-Width: %u\r\n"
                        "X-Image-Height: %u\r\nX-Image-Mode: %s\r\n\r\n",boundary,(unsigned)i,
                        files[i].width,files[i].height,files[i].background?"cover":"contain") < 0) return false;
        while ((n=fread(buffer,1,sizeof(buffer),files[i].file))) {
            total+=n;
            if (total>VP_IMAGE_BATCH_SOURCE_MAX || fwrite(buffer,1,n,out)!=n) return false;
        }
        if (!total || ferror(files[i].file) || fputs("\r\n",out)<0) return false;
    }
    return fprintf(out,"--%s--\r\n",boundary)>0 && fflush(out)==0;
}
static bool line(FILE *f, char *out, size_t capacity) {
    size_t n;
    if (!fgets(out,(int)capacity,f)) return false;
    n=strlen(out);
    if (n<2 || out[n-2]!='\r' || out[n-1]!='\n') return false;
    out[n-2]=0;
    return true;
}
static bool decimal(const char *s, size_t max, size_t *out) {
    size_t value=0;
    if (!*s) return false;
    for (;*s;s++) {
        if (*s<'0' || *s>'9' || value>(max-(size_t)(*s-'0'))/10) return false;
        value=value*10+(size_t)(*s-'0');
        if (value>max) return false;
    }
    *out=value; return true;
}
bool vp_image_batch_parse(FILE *in, const char *boundary, size_t count, VpImageBatchResult *results) {
    char text[512], delimiter[80]; bool seen[VP_IMAGE_BATCH_MAX]={false};
    long total;
    if (!in || !results || !valid_boundary(boundary) || !count || count>VP_IMAGE_BATCH_MAX ||
        fseek(in,0,SEEK_END) || (total=ftell(in))<0 || (unsigned long)total>VP_IMAGE_BATCH_RESPONSE_MAX ||
        fseek(in,0,SEEK_SET)) return false;
    memset(results,0,count*sizeof(*results));
    (void)snprintf(delimiter,sizeof(delimiter),"--%s",boundary);
    if (!line(in,text,sizeof(text)) || strcmp(text,delimiter)) return false;
    for (size_t part=0;part<count;part++) {
        size_t id=0,status=0,length=0,headers=0; unsigned fields=0;
        VpImageBatchResult result={0}; char type[32]={0};
        while (true) {
            char *value; unsigned field=0;
            if (!line(in,text,sizeof(text)) || (headers+=strlen(text)+2)>4096) return false;
            if (!*text) break;
            value=strchr(text,':'); if (!value) return false;
            *value++=0; while (*value==' ' || *value=='\t') value++;
            if (!strcasecmp(text,"X-Image-ID")) { field=1; if (!decimal(value,count-1,&id)) return false; }
            else if (!strcasecmp(text,"X-Image-Status")) { field=2; if (!decimal(value,599,&status) || status<100) return false; }
            else if (!strcasecmp(text,"Content-Length")) { field=4; if (!decimal(value,VP_IMAGE_BATCH_OUTPUT_MAX,&length)) return false; }
            else if (!strcasecmp(text,"Content-Type")) {
                field=8; if (strlen(value)>=sizeof(type)) return false;
                strcpy(type,value);
            } else if (!strcasecmp(text,"Retry-After")) {
                field=16; if (strlen(value)>=sizeof(result.retry_after)) return false;
                strcpy(result.retry_after,value);
            } else return false;
            if (fields&field) return false;
            fields|=field;
        }
        if ((fields&15)!=15 || seen[id] || (status==200?strcmp(type,"image/png"):strcmp(type,"text/plain"))) return false;
        result.status=(unsigned)status; result.length=length; result.offset=ftell(in);
        if (result.offset<0 || length>(size_t)(total-result.offset)) return false;
        if (status==200) {
            unsigned char signature[8];
            if (length<8 || fread(signature,1,8,in)!=8 || memcmp(signature,"\211PNG\r\n\032\n",8)) return false;
        }
        if (fseek(in,result.offset+(long)length,SEEK_SET) || fgetc(in)!='\r' || fgetc(in)!='\n' ||
            !line(in,text,sizeof(text))) return false;
        results[id]=result; seen[id]=true;
        if (part+1==count) {
            size_t n=strlen(delimiter);
            if (strncmp(text,delimiter,n) || strcmp(text+n,"--") || fgetc(in)!=EOF) return false;
        } else if (strcmp(text,delimiter)) return false;
    }
    return !ferror(in);
}
