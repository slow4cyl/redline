// Full control/status dump for the NvAPI voltage-rail API.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef void *(*qif_t)(unsigned int id);
typedef int (*init_t)(void);
typedef int (*enumgpu_t)(void **handles, unsigned int *count);
typedef int (*rail_t)(void *gpu, void *params);

static uint32_t rd32(const uint8_t *b, uint32_t o) { uint32_t v; memcpy(&v, b + o, 4); return v; }
static int32_t rdi32(const uint8_t *b, uint32_t o) { int32_t v; memcpy(&v, b + o, 4); return v; }
static void wri32(uint8_t *b, uint32_t o, uint32_t v) { memcpy(b + o, &v, 4); }

static void dump(const char *tag, const uint8_t *b, size_t n) {
  printf("--- %s nonzero ---\n", tag);
  for (size_t o = 0; o + 4 <= n; o += 4) {
    uint32_t v = rd32(b, o);
    if (!v) continue;
    printf("+0x%04zx = 0x%08x (%d)\n", o, v, rdi32(b, o));
  }
}

static void row(const char *tag, const uint8_t *b, uint32_t base) {
  printf("%s @0x%x:", tag, base);
  for (uint32_t o = 0; o < 0x54; o += 4) {
    if (o % 16 == 0) printf("\n  +0x%02x:", o);
    printf(" %d", rdi32(b, base + o));
  }
  printf("\n");
}

int main(int argc, char **argv) {
  (void)argc; (void)argv;
  void *h = dlopen("libnvidia-api.so.1", RTLD_NOW | RTLD_LOCAL);
  if (!h) { fprintf(stderr, "dlopen failed\n"); return 1; }
  qif_t q = (qif_t)dlsym(h, "nvapi_QueryInterface");
  init_t init = (init_t)q(0x0150E828);
  enumgpu_t enumgpu = (enumgpu_t)q(0xE5AC921F);
  if (!q || !init || !enumgpu || init() != 0) { fprintf(stderr, "nvapi init failed\n"); return 1; }
  void *gpus[8] = {0}; unsigned int n = 0;
  if (enumgpu(gpus, &n) != 0 || n == 0) { fprintf(stderr, "no gpu\n"); return 1; }
  rail_t ctl_get = (rail_t)q(0xA3070DB0u);
  rail_t st_get = (rail_t)q(0x5D0634EEu);

  static uint8_t buf[0xac8];
  for (unsigned ver = 1; ver <= 2; ver++) {
    uint32_t version = (ver << 16) | 0x0ac8u;
    memset(buf, 0, sizeof(buf));
    wri32(buf, 0, version);
    wri32(buf, 4, 3);
    int st = ctl_get ? ctl_get(gpus[0], buf) : -999;
    printf("\n=== CONTROL v%u status=%d ===\n", ver, st);
    if (st == 0) {
      dump("control", buf, sizeof(buf));
      row("rail0", buf, 0x48);
      row("rail1", buf, 0x9c);
    }
  }
  for (unsigned ver = 1; ver <= 2; ver++) {
    uint32_t version = (ver << 16) | 0x0ac8u;
    memset(buf, 0, sizeof(buf));
    wri32(buf, 0, version);
    wri32(buf, 4, 3);
    int st = st_get ? st_get(gpus[0], buf) : -999;
    printf("\n=== STATUS v%u status=%d ===\n", ver, st);
    if (st == 0) {
      dump("status", buf, 0x140);
      row("rail0", buf, 0x48);
      row("rail1", buf, 0x9c);
    }
  }
  return 0;
}
