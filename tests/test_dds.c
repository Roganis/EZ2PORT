/* test_dds.c - BC3 round trip: a gradient with a soft alpha edge comes back
 * within a few levels, a flat block exactly, and the DDS container parses
 * with the right mip chain. */
#include "../ez2/dds.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    int w = 37, h = 22, x, y, k, fails = 0, maxd = 0;
    unsigned char *img = malloc((size_t)w * h * 4), *back = malloc((size_t)w * h * 4), *blocks;
    long sum = 0;
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        unsigned char *p = img + ((size_t)y * w + x) * 4;
        p[0] = (unsigned char)(x * 255 / (w - 1)); p[1] = (unsigned char)(y * 255 / (h - 1)); p[2] = 128;
        p[3] = (unsigned char)(x < 10 ? 255 : x > 30 ? 0 : (30 - x) * 255 / 20);
    }
    blocks = malloc(ez2_bc3_size(w, h));
    ez2_bc3_encode(img, w, h, blocks);
    ez2_bc3_decode(blocks, w, h, back);
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) for (k = 0; k < 4; k++) {
        int d = abs((int)img[((size_t)y * w + x) * 4 + k] - (int)back[((size_t)y * w + x) * 4 + k]);
        if (d > maxd) maxd = d;
        sum += d;
    }
    printf("gradient: max err %d, mean %.2f\n", maxd, (double)sum / (w * h * 4));
    if (maxd > 24 || (double)sum / (w * h * 4) > 3.0) { puts("FAIL gradient error"); fails++; }
    /* a flat opaque block is exact */
    for (k = 0; k < 16 * 4; k += 4) { img[k] = 40; img[k + 1] = 200; img[k + 2] = 90; img[k + 3] = 255; }
    ez2_bc3_encode(img, 4, 4, blocks);
    ez2_bc3_decode(blocks, 4, 4, back);
    if (abs(back[0] - 40) > 4 || abs(back[1] - 200) > 2 || abs(back[2] - 90) > 4 || back[3] != 255) { puts("FAIL flat block"); fails++; }
    /* the container */
    {
        unsigned char *rgba; int rw, rh;
        const char *path = "test_dds_tmp.dds";
        if (!ez2_dds_write(path, img, w, h)) { puts("FAIL write"); fails++; }
        else if (!ez2_dds_read_rgba(path, &rgba, &rw, &rh) || rw != w || rh != h) { puts("FAIL read"); fails++; }
        else {
            FILE *f = fopen(path, "rb"); unsigned char hdr[128]; size_t n = fread(hdr, 1, 128, f); fclose(f);
            if (n != 128 || hdr[28] != 6) { printf("FAIL mips %d\n", hdr[28]); fails++; }  /* 37 -> 6 levels */
            free(rgba);
        }
        remove(path);
    }
    free(img); free(back); free(blocks);
    puts(fails ? "test_dds: FAIL" : "test_dds: ok");
    return fails ? 1 : 0;
}
