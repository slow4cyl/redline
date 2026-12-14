// Safe field-isolation test for the NvAPI voltage-rail control.
// Usage: nvapi_volt_test <rail 0|1> <field 1..4> <delta_uv>
// Reads control v1, adds delta_uv to one field, SETs, reads status, restores
// the complete original block, and verifies byte-identical readback.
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

#define CTRL_SZ 0x0ac8u
#define CTRL_VER 0x00010ac8u
#define STATUS_VER 0x00010ac8u
#define REC_BASE(rail) (0x48u + 0x54u * (rail))

static uint32_t rd32(const uint8_t *b, uint32_t o) { uint32_t v; memcpy(&v, b + o, 4); return v; }
static int32_t rdi32(const uint8_t *b, uint32_t o) { int32_t v; memcpy(&v, b + o, 4); return v; }
static void wri32(uint8_t *b, uint32_t o, uint32_t v) { memcpy(b + o, &v, 4); }

static void row(const char *tag, const uint8_t *b, int rail) {
  uint32_t base = REC_BASE(rail);
  printf("%s rail%d @0x%x:", tag, rail, base);
  for (uint32_t o = 0; o < 0x28; o += 4) printf(" %d", rdi32(b, base + o));
  printf("\n");
}

int main(int argc, char **argv) {
  if (argc != 4) { fprintf(stderr, "usage: %s <rail 0|1> <field 1..4> <delta_uv>\n", argv[0]); return 1; }
  int rail = atoi(argv[1]);
  int field = atoi(argv[2]);
  int32_t delta = (int32_t)strtol(argv[3], NULL, 0);
  if ((rail != 0 && rail != 1) || field < 1 || field > 4) { fprintf(stderr, "bad rail/field\n"); return 1; }

  void *h = dlopen("libnvidia-api.so.1", RTLD_NOW | RTLD_LOCAL);
  if (!h) { fprintf(stderr, "dlopen failed\n"); return 1; }
  qif_t q = (qif_t)dlsym(h, "nvapi_QueryInterface");
  init_t init = (init_t)q(0x0150E828);
  enumgpu_t enumgpu = (enumgpu_t)q(0xE5AC921F);
  if (!q || !init || !enumgpu || init() != 0) { fprintf(stderr, "nvapi init failed\n"); return 1; }
  void *gpus[8] = {0}; unsigned int n = 0;
  if (enumgpu(gpus, &n) != 0 || n == 0) { fprintf(stderr, "no gpu\n"); return 1; }
  rail_t ctl_get = (rail_t)q(0xA3070DB0u);
  rail_t ctl_set = (rail_t)q(0x87C55C8Au);
  rail_t st_get = (rail_t)q(0x5D0634EEu);
  if (!ctl_get || !ctl_set || !st_get) { fprintf(stderr, "missing rail functions\n"); return 1; }

  static uint8_t orig[CTRL_SZ], work[CTRL_SZ], back[CTRL_SZ], st[CTRL_SZ];
  uint32_t mask = 1u << rail;

  memset(orig, 0, sizeof(orig)); wri32(orig, 0, CTRL_VER); wri32(orig, 4, mask);
  int r = ctl_get(gpus[0], orig);
  printf("baseline GET status=%d\n", r);
  if (r != 0) return 1;
  row("baseline", orig, rail);

  memcpy(work, orig, CTRL_SZ);
  int32_t old = rdi32(work, REC_BASE(rail) + 4u * (uint32_t)field);
  wri32(work, REC_BASE(rail) + 4u * (uint32_t)field, (uint32_t)(old + delta));
  printf("changing rail%d field%d: %d -> %d uV\n", rail, field, old, old + delta);

  r = ctl_set(gpus[0], work);
  printf("SET status=%d\n", r);
  if (r != 0) return 1;

  memset(back, 0, sizeof(back)); wri32(back, 0, CTRL_VER); wri32(back, 4, mask);
  r = ctl_get(gpus[0], back);
  printf("post-SET GET status=%d\n", r);
  if (r == 0) row("post-SET", back, rail);

  memset(st, 0, sizeof(st)); wri32(st, 0, STATUS_VER); wri32(st, 4, 3);
  r = st_get(gpus[0], st);
  printf("post-SET STATUS status=%d\n", r);
  if (r == 0) row("status", st, rail);

  // Restore the exact original control block.
  r = ctl_set(gpus[0], orig);
  printf("RESTORE SET status=%d\n", r);
  if (r != 0) { fprintf(stderr, "RESTORE FAILED - manual restore needed\n"); return 1; }

  memset(back, 0, sizeof(back)); wri32(back, 0, CTRL_VER); wri32(back, 4, mask);
  r = ctl_get(gpus[0], back);
  printf("verify GET status=%d\n", r);
  if (r != 0 || memcmp(orig, back, CTRL_SZ) != 0) {
    fprintf(stderr, "RESTORE VERIFY MISMATCH\n");
    return 1;
  }
  printf("RESTORE VERIFIED byte-identical\n");
  return 0;
}
