// Read-only probe of NVIDIA's private NvAPI voltage-rail controls.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *(*qif_t)(unsigned int id);
typedef int (*init_t)(void);
typedef int (*enumgpu_t)(void **handles, unsigned int *count);
typedef int (*rail_t)(void *gpu, void *params);

static uint32_t rd32(const uint8_t *b, uint32_t o) { uint32_t v; memcpy(&v, b + o, 4); return v; }
static int32_t rdi32(const uint8_t *b, uint32_t o) { int32_t v; memcpy(&v, b + o, 4); return v; }
static void wri32(uint8_t *b, uint32_t o, uint32_t v) { memcpy(b + o, &v, 4); }

static void dump(const char *tag, const uint8_t *b, size_t n) {
  printf("--- %s ---\n", tag);
  for (size_t o = 0; o + 4 <= n; o += 4) {
    if (rd32(b, o) == 0) continue;
    printf("+0x%03zx = 0x%08x (%d)\n", o, rd32(b, o), rdi32(b, o));
  }
}

static rail_t get_fn(qif_t q, unsigned int id, const char *name) {
  rail_t f = (rail_t)q(id);
  printf("query %s (0x%08x) -> %p\n", name, id, (void *)f);
  return f;
}

int main(void) {
  void *h = dlopen("libnvidia-api.so.1", RTLD_NOW | RTLD_LOCAL);
  if (!h) h = dlopen("/usr/lib/libnvidia-api.so.1", RTLD_NOW | RTLD_LOCAL);
  if (!h) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 1; }
  qif_t q = (qif_t)dlsym(h, "nvapi_QueryInterface");
  if (!q) { fprintf(stderr, "no nvapi_QueryInterface\n"); return 1; }
  init_t init = (init_t)q(0x0150E828);
  enumgpu_t enumgpu = (enumgpu_t)q(0xE5AC921F);
  printf("Initialize=%p EnumPhysicalGPUs=%p\n", (void *)init, (void *)enumgpu);
  if (!init || init() != 0) { fprintf(stderr, "NvAPI_Initialize failed\n"); return 1; }
  void *gpus[8] = {0};
  unsigned int n = 0;
  if (!enumgpu || enumgpu(gpus, &n) != 0 || n == 0) { fprintf(stderr, "no GPUs\n"); return 1; }
  printf("gpus=%u handle0=%p\n", n, gpus[0]);

  rail_t ctl_get = get_fn(q, 0xA3070DB0u, "VoltVoltRailsGetControl");
  rail_t ctl_set = get_fn(q, 0x87C55C8Au, "VoltVoltRailsSetControl");
  rail_t st_get  = get_fn(q, 0x5D0634EEu, "VoltVoltRailsGetStatus");
  rail_t info    = get_fn(q, 0x2C73AFDCu, "VoltVoltRailsGetInfo");
  (void)ctl_set;

  static const struct { uint32_t ver; const char *name; } vers[] = {
    {0x00010ac8u, "v1/0xac8"}, {0x00020ac8u, "v2/0xac8"}, {0x00030ac8u, "v3/0xac8"},
    {0x00010d00u, "v1/0xd00"}, {0x00020d00u, "v2/0xd00"},
  };
  static uint8_t buf[0x4000];

  for (unsigned i = 0; i < sizeof(vers)/sizeof(vers[0]); i++) {
    if (!ctl_get) break;
    memset(buf, 0, sizeof(buf));
    wri32(buf, 0, vers[i].ver);
    wri32(buf, 4, 3);
    int st = ctl_get(gpus[0], buf);
    printf("\nGET_CONTROL %s status=%d (0x%x)\n", vers[i].name, st, st);
    if (st == 0) dump("control", buf, 0x120);
  }

  for (unsigned i = 0; i < sizeof(vers)/sizeof(vers[0]); i++) {
    if (!st_get) break;
    memset(buf, 0, sizeof(buf));
    wri32(buf, 0, vers[i].ver);
    wri32(buf, 4, 3);
    int st = st_get(gpus[0], buf);
    printf("\nGET_STATUS %s status=%d (0x%x)\n", vers[i].name, st, st);
    if (st == 0) dump("status", buf, 0x120);
  }

  if (info) {
    memset(buf, 0, sizeof(buf));
    wri32(buf, 0, 0x00010ac8u);
    int st = info(gpus[0], buf);
    printf("\nGET_INFO v1/0xac8 status=%d (0x%x)\n", st, st);
    if (st == 0) dump("info", buf, 0x120);
  }
  return 0;
}
