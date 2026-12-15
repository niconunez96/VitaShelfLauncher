#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Reproduce the target formatter output observed in the reported .statezu file.
 * Compile with -Dsnprintf=vp_test_snprintf to exercise the real path resolver. */
int vp_test_snprintf(char *out,size_t cap,const char *format,...) {
    va_list args;
    int result;
    va_start(args,format);
    result=vsnprintf(out,cap,!strcmp(format,"%s.state%zu")?"%s.statezu":format,args);
    va_end(args);
    return result;
}
