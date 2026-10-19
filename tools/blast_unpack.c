/*
 * Standalone PKWARE DCL unpacker using blast()
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "blast.h"

struct in_ctx {
    const unsigned char *data;
    size_t left;
};

static unsigned infun(void *how, unsigned char **buf) {
    struct in_ctx *ctx = (struct in_ctx *)how;
    *buf = (unsigned char *)ctx->data;
    unsigned n = (unsigned)ctx->left;
    ctx->data += n;
    ctx->left = 0;
    return n;
}

struct out_ctx {
    FILE *out;
    size_t written;
};

static int outfun(void *how, unsigned char *buf, unsigned len) {
    struct out_ctx *ctx = (struct out_ctx *)how;
    fwrite(buf, 1, len, ctx->out);
    ctx->written += len;
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "Usage: %s <shr_file> <offset> <csize> <output_file>\n", argv[0]);
        return 1;
    }
    const char *path = argv[1];
    long offset = atol(argv[2]);
    long csize = atol(argv[3]);
    const char *outpath = argv[4];

    FILE *f = fopen(path, "rb");
    if (!f) { perror("open input"); return 1; }
    fseek(f, offset, SEEK_SET);
    unsigned char *cbuf = (unsigned char *)malloc(csize);
    if (!cbuf) { fclose(f); fprintf(stderr, "malloc failed\n"); return 1; }
    if (fread(cbuf, 1, csize, f) != (size_t)csize) {
        free(cbuf); fclose(f); fprintf(stderr, "fread failed\n"); return 1;
    }
    fclose(f);

    FILE *outf = fopen(outpath, "wb");
    if (!outf) { free(cbuf); perror("open output"); return 1; }

    struct in_ctx ictx = { cbuf, (size_t)csize };
    struct out_ctx octx = { outf, 0 };

    int res = blast(infun, &ictx, outfun, &octx, NULL, NULL);
    fclose(outf);
    free(cbuf);

    if (res != 0) {
        fprintf(stderr, "blast error: %d\n", res);
        return res;
    }
    return 0;
}
