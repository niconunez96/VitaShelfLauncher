#include "image_batch_transport.h"
#include <string.h>

static uint64_t now(const VpImageBatchIO *io) {
    return io->clock_us ? io->clock_us(io->context) : 0;
}
static bool path_suffix(char *out, size_t capacity, const char *base, const char *suffix) {
    int n=snprintf(out,capacity,"%s%s",base,suffix);
    if (n<0 || n>=(int)capacity) { if (capacity) out[0]=0; return false; }
    return true;
}
static bool publish(FILE *response, const VpImageBatchResult *result, const char *destination) {
    char path[VP_PATH+64]; unsigned char buffer[4096]; FILE *out;
    size_t left=result->length; bool ok=true;
    unsigned char header[29];
    if (left<sizeof(header) || fseek(response,result->offset,SEEK_SET) ||
        fread(header,1,sizeof(header),response)!=sizeof(header) || !vp_safe_cover_png(header,sizeof(header))) return false;
    if (!path_suffix(path,sizeof(path),destination,".validated") ||
        fseek(response,result->offset,SEEK_SET) || !(out=fopen(path,"wb"))) return false;
    while (left) {
        size_t n=left<sizeof(buffer)?left:sizeof(buffer);
        if (fread(buffer,1,n,response)!=n || fwrite(buffer,1,n,out)!=n) { ok=false; break; }
        left-=n;
    }
    if (fclose(out)) ok=false;
    if (ok) ok=rename(path,destination)==0;
    if (!ok) (void)remove(path);
    return ok;
}
static bool single(VpImageTransform *image, const char *source, const char *service,
                    const char *response, const VpImageBatchIO *io, VpImageBatchMetrics *metrics) {
    char url[VP_URL+96]; VpBatchHttpResult http={0}; FILE *f; long n;
    VpImageBatchResult result={.status=200}; unsigned char signature[8];
    if (snprintf(url,sizeof(url),"%s%swidth=%u&height=%u&mode=%s",service,
                 strchr(service,'?')?"&":"?",image->background?480U:256U,
                 image->background?272U:320U,image->background?"cover":"contain")>=(int)sizeof(url)) return false;
    metrics->posts++; metrics->parts++;
    if (!io->post(url,image->bearer_token,
                  "application/octet-stream",source,response,&http,io->context) ||
        http.status!=200 || !(f=fopen(response,"rb"))) return false;
    uint64_t started=now(io);
    bool ok=fseek(f,0,SEEK_END)==0 && (n=ftell(f))>=8 && (unsigned long)n<=VP_IMAGE_BATCH_OUTPUT_MAX &&
            fseek(f,0,SEEK_SET)==0 && fread(signature,1,8,f)==8 && !memcmp(signature,"\211PNG\r\n\032\n",8);
    if (ok && io->cancelled && io->cancelled(io->context)) ok=false;
    if (ok) { result.length=(size_t)n; ok=publish(f,&result,image->destination); }
    fclose(f); metrics->publish_us+=now(io)-started; return ok;
}
/* All paths are derived locally. Never use a filename or URL from the response. */
void vp_image_batch_run(VpImageTransform *images, size_t count, const char *service,
                        VpImageBatchTransport *state, const VpImageBatchIO *io) {
    char sources[VP_IMAGE_BATCH_MAX][VP_PATH+64], upload[VP_PATH+64], response[VP_PATH+64];
    char endpoint[VP_URL+32]; bool staged[VP_IMAGE_BATCH_MAX]={false};
    char boundary[80], content_type[128];
    if (!images || !count || count>VP_IMAGE_BATCH_MAX || !service || !state || !io || !io->stage || !io->post) return;
    memset(&state->metrics,0,sizeof(state->metrics));
    for (size_t i=0;i<count;i++) images[i].ready=false;
    if (!path_suffix(upload,sizeof(upload),images[0].destination,".batch") ||
        !path_suffix(response,sizeof(response),images[0].destination,".response")) return;
    uint64_t started=now(io);
    for (size_t i=0;i<count;i++) {
        sources[i][0]=0;
        if ((!io->cancelled || !io->cancelled(io->context)) &&
            path_suffix(sources[i],sizeof(sources[i]),images[i].destination,".source"))
            staged[i]=io->stage(&images[i],sources[i],io->context);
        if (staged[i]) state->metrics.staged++;
    }
    state->metrics.stage_us=now(io)-started;
    /* A custom legacy endpoint may not end in /image. It remains single-only. */
    bool batch_endpoint=!io->single_only && vp_image_batch_endpoint(service,endpoint,sizeof(endpoint));
    for (size_t start=0;start<count;) {
        size_t end=start+1;
        const char *token=images[start].bearer_token?images[start].bearer_token:"";
        while (end<count && !strcmp(token,images[end].bearer_token?images[end].bearer_token:"")) end++;
        for (unsigned attempt=0;attempt<2;attempt++) {
            VpImageBatchFile files[VP_IMAGE_BATCH_MAX]={{0}};
            VpImageBatchResult results[VP_IMAGE_BATCH_MAX]; size_t map[VP_IMAGE_BATCH_MAX], used=0;
            VpBatchHttpResult http={0}; FILE *body=NULL,*reply=NULL; char response_boundary[80];
            if (io->cancelled && io->cancelled(io->context)) break;
            started=now(io);
            for (size_t i=start;i<end;i++) if (staged[i] && !images[i].ready) {
                if (state->unsupported || !batch_endpoint) {
                    if (attempt==0 && (!io->cancelled || !io->cancelled(io->context)))
                        images[i].ready=single(&images[i],sources[i],service,response,io,&state->metrics);
                } else {
                    files[used]=(VpImageBatchFile){fopen(sources[i],"rb"),images[i].background?480U:256U,
                                                  images[i].background?272U:320U,images[i].background};
                    map[used++]=i;
                }
            }
            if (!used) break;
            bool ok=vp_image_batch_select_boundary(files,used,boundary,sizeof(boundary));
            if (ok) {
                int n=snprintf(content_type,sizeof(content_type),"multipart/form-data; boundary=%s",boundary);
                ok=n>0 && n<(int)sizeof(content_type);
            }
            if (ok) body=fopen(upload,"wb");
            ok=ok && body && vp_image_batch_write(body,boundary,files,used);
            if (body && fclose(body)) ok=false;
            for (size_t j=0;j<used;j++) if (files[j].file) fclose(files[j].file);
            state->metrics.prepare_us+=now(io)-started;
            if (!ok) break;
            state->metrics.posts++; state->metrics.parts+=used;
            if (!io->post(endpoint,token,content_type,
                                 upload,response,&http,io->context)) break;
            if (http.status==404 || http.status==405 || http.status==501) {
                state->unsupported=true;
                for (size_t j=0;j<used;j++) {
                    size_t i=map[j];
                    if (!io->cancelled || !io->cancelled(io->context))
                        images[i].ready=single(&images[i],sources[i],service,response,io,&state->metrics);
                }
                break;
            }
            if (http.status!=200 || !vp_image_batch_boundary(http.content_type,response_boundary,sizeof(response_boundary)) ||
                !(reply=fopen(response,"rb"))) break;
            started=now(io);
            ok=vp_image_batch_parse(reply,response_boundary,used,results);
            if (ok) for (size_t j=0;j<used;j++) {
                size_t i=map[j];
                if (io->cancelled && io->cancelled(io->context)) break;
                if (results[j].status==200) images[i].ready=publish(reply,&results[j],images[i].destination);
                else if (attempt==0 && io->retry) {
                    uint64_t retry_started=now(io);
                    io->retry(results[j].status,results[j].retry_after,io->context);
                    started+=now(io)-retry_started;
                }
            }
            fclose(reply);
            state->metrics.publish_us+=now(io)-started;
            if (!ok) break;
        }
        start=end;
    }
    for (size_t i=0;i<count;i++) {
        if (images[i].ready) state->metrics.ready++;
        if (*sources[i]) (void)remove(sources[i]);
    }
    (void)remove(upload); (void)remove(response);
}
