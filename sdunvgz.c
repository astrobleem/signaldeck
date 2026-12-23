/* Private gzip subprocess: validate before signaldeck publishes the output. */
#include <stdio.h>
#include "vgz.h"
#include "sd-paths.h"
#include "sd-help.h"

int main(int argc, char **argv)
{
    FILE *in;
    int failed;
    if (sd_show_help(argc, argv,
        "Unpack a gzip-compressed VGZ music file to standard output (max 512 KiB).\n"
        "Usage: " SD_VGZ_CMD " FILE.VGZ > FILE.VGM\n"
        "Use output only on success. The Modland browser calls this automatically.\n"))
        return 0;
    if(argc!=2 || !(in=fopen(argv[1],"rb"))) return 1;
    failed=vgz_unpack(in,stdout,512UL*1024UL);
    fclose(in);
    return failed || fflush(stdout);
}
