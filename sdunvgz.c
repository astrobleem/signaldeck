/* Private gzip subprocess: validate before signaldeck publishes the output. */
#include <stdio.h>
#include "vgz.h"

int main(int argc, char **argv)
{
    FILE *in;
    int failed;
    if(argc!=2 || !(in=fopen(argv[1],"rb"))) return 1;
    failed=vgz_unpack(in,stdout,512UL*1024UL);
    fclose(in);
    return failed || fflush(stdout);
}
