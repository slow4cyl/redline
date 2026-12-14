// Read-only decoder for the 620-gen CLK_DOMAINS family.
// GET_INFO 0x20809019 (10800 B) and GET_CONTROL 0x2080901b (1980 B).
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define NV_IOCTL_MAGIC 'F'
#define NV_IOCTL_BASE 200
#define NV_ESC_REGISTER_FD (NV_IOCTL_BASE + 1)
#define NV_ESC_RM_CONTROL 0x2a
#define NV_ESC_RM_ALLOC 0x2b
#define NV01_ROOT 0x00000000U
#define NV01_DEVICE_0 0x00000080U
#define NV20_SUBDEVICE_0 0x00002080U
#define CTRL_SZ 1980U
#define INFO_SZ 10800U
#define GET_INFO_CMD 0x20809019U
#define GET_CTRL_CMD 0x2080901bU
#define MEASURE_CMD 0x20809006U

typedef uint32_t NvHandle;
typedef struct { int ctl_fd; } nv_ioctl_register_fd_t;
typedef struct { NvHandle hRoot; NvHandle hObjectParent; NvHandle hObjectNew; uint32_t hClass; uint64_t pAllocParms __attribute__((aligned(8))); uint32_t paramsSize; uint32_t status; } NVOS21_PARAMETERS;
typedef struct { NvHandle hClient; NvHandle hObject; uint32_t cmd; uint32_t flags; uint64_t params __attribute__((aligned(8))); uint32_t paramsSize; uint32_t status; } NVOS54_PARAMETERS;
typedef struct { uint32_t deviceId; NvHandle hClientShare; NvHandle hTargetClient; NvHandle hTargetDevice; uint32_t flags; uint64_t vaSpaceSize __attribute__((aligned(8))); uint64_t vaStartInternal __attribute__((aligned(8))); uint64_t vaLimitInternal __attribute__((aligned(8))); uint32_t vaMode; } NV0080_ALLOC_PARAMETERS;
typedef struct { uint32_t subDeviceId; } NV2080_ALLOC_PARAMETERS;

static int rm_alloc(int fd, NVOS21_PARAMETERS *p) {
  if (ioctl(fd, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_ALLOC, NVOS21_PARAMETERS), p) < 0) { fprintf(stderr, "ALLOC errno=%s\n", strerror(errno)); return -1; }
  if (p->status) { fprintf(stderr, "ALLOC status=0x%08x\n", p->status); return -1; }
  return 0;
}
static uint32_t send_ctrl(int fd, NvHandle client, NvHandle obj, uint32_t cmd, void *params, uint32_t size) {
  NVOS54_PARAMETERS c = { .hClient = client, .hObject = obj, .cmd = cmd, .params = (uintptr_t)params, .paramsSize = size };
  if (ioctl(fd, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_CONTROL, NVOS54_PARAMETERS), &c) < 0) { return 0xffffffffU; }
  return c.status;
}
static void measure(int fd, NvHandle client, NvHandle obj, uint32_t mask, uint32_t *khz, uint32_t *st) {
  uint32_t p[2] = { mask, 0U };
  *st = send_ctrl(fd, client, obj, MEASURE_CMD, p, 8U);
  *khz = p[1];
}
static uint32_t rd32(const uint8_t *b, uint32_t off) { uint32_t v; memcpy(&v, b + off, 4); return v; }

int main(int argc, char **argv) {
  int want_hex = (argc > 1 && !strcmp(argv[1], "hex"));
  int ctl = open("/dev/nvidiactl", O_RDWR | O_CLOEXEC);
  int card = open("/dev/nvidia0", O_RDWR | O_CLOEXEC);
  if (ctl < 0 || card < 0) { perror("open"); return 1; }
  nv_ioctl_register_fd_t regfd = { .ctl_fd = ctl };
  if (ioctl(card, _IOWR(NV_IOCTL_MAGIC, NV_ESC_REGISTER_FD, nv_ioctl_register_fd_t), &regfd) < 0) { perror("register_fd"); return 1; }
  NVOS21_PARAMETERS root = { .hClass = NV01_ROOT };
  if (rm_alloc(ctl, &root)) return 1;
  NvHandle client = root.hObjectNew;
  NV0080_ALLOC_PARAMETERS dp = { .deviceId = 0 };
  NVOS21_PARAMETERS dev = { .hRoot = client, .hObjectParent = client, .hClass = NV01_DEVICE_0, .pAllocParms = (uintptr_t)&dp, .paramsSize = sizeof(dp) };
  if (rm_alloc(ctl, &dev)) return 1;
  NV2080_ALLOC_PARAMETERS sp = { .subDeviceId = 0 };
  NVOS21_PARAMETERS sub = { .hRoot = client, .hObjectParent = dev.hObjectNew, .hClass = NV20_SUBDEVICE_0, .pAllocParms = (uintptr_t)&sp, .paramsSize = sizeof(sp) };
  if (rm_alloc(ctl, &sub)) return 1;
  NvHandle subdev = sub.hObjectNew;

  static uint8_t info[INFO_SZ];
  memset(info, 0, sizeof(info));
  uint32_t st = send_ctrl(ctl, client, subdev, GET_INFO_CMD, info, INFO_SZ);
  printf("=== 9019 GET_INFO status=0x%08x size=%u ===\n", st, INFO_SZ);
  if (st == 0) {
    printf("header:");
    for (uint32_t o = 0; o < 48; o += 4) printf(" +%02u=%u(0x%x)", o, rd32(info, o), rd32(info, o));
    printf("\n");
    uint32_t dm = rd32(info, 8); // candidate: mask at +8? print anyway
    printf("word+8=0x%08x (candidate domain_mask)\n", dm);
    for (int i = 0; i < 32; i++) {
      uint32_t base = 48 + i * 336;
      uint32_t w0 = rd32(info, base), w1 = rd32(info, base + 4), w2 = rd32(info, base + 8), w3 = rd32(info, base + 12);
      int nz = 0;
      for (uint32_t o = 0; o + 4 <= 336; o += 4) if (rd32(info, base + o)) { nz = 1; break; }
      if (!nz) continue;
      printf("entry[%2d] base=%5u w0=%08x w1(dom)=%08x w2=%08x w3=%08x\n", i, base, w0, w1, w2, w3);
      // print all nonzero words in this entry, compact
      int cnt = 0;
      for (uint32_t o = 0; o + 4 <= 336; o += 4) {
        uint32_t v = rd32(info, base + o);
        if (v && cnt < 30) { printf("      +0x%03x = %u (0x%x)\n", o, v, v); cnt++; }
      }
    }
  }

  static uint8_t blk[CTRL_SZ];
  const uint32_t masks[] = { 0xffU, 0x1fU, 0xffffffffU };
  for (unsigned mi = 0; mi < 3; mi++) {
    memset(blk, 0, sizeof(blk));
    uint32_t m = masks[mi];
    memcpy(blk + 4, &m, 4);
    st = send_ctrl(ctl, client, subdev, GET_CTRL_CMD, blk, CTRL_SZ);
    printf("\n=== 901b GET_CONTROL mask@+4=0x%08x status=0x%08x ===\n", m, st);
    if (st != 0) continue;
    printf("header words:");
    for (uint32_t o = 0; o < 60; o += 4) printf(" +%02u=%u(0x%x)", o, rd32(blk, o), rd32(blk, o));
    printf("\n");
    int nrec = 0;
    for (int r = 0; r < 32; r++) {
      uint32_t base = 60 + 60 * r;
      int nz = 0;
      for (uint32_t o = 0; o + 4 <= 60; o += 4) if (rd32(blk, base + o)) { nz = 1; break; }
      if (!nz) continue;
      nrec++;
      if (r < 12) {
        printf("rec[%2d] @+%4u:", r, base);
        for (uint32_t o = 0; o + 4 <= 60; o += 4) printf(" %u", rd32(blk, base + o));
        printf("\n");
      }
    }
    printf("nonzero records: %d\n", nrec);
    if (want_hex) {
      char path[128];
      snprintf(path, sizeof(path), "/tmp/opencode/ctrl-mask-%08x.bin", m);
      FILE *f = fopen(path, "wb"); if (f) { fwrite(blk, 1, CTRL_SZ, f); fclose(f); printf("wrote %s\n", path); }
    }
  }

  memset(blk, 0, sizeof(blk));
  uint32_t m = 0xffU; memcpy(blk + 4, &m, 4);
  send_ctrl(ctl, client, subdev, GET_CTRL_CMD, blk, CTRL_SZ);
  FILE *f = fopen("/tmp/opencode/ctrl-baseline.bin", "wb");
  if (f) { fwrite(blk, 1, CTRL_SZ, f); fclose(f); }
  if (want_hex && st == 0) {
    printf("\nfull baseline hex (1980 bytes):\n");
    for (uint32_t o = 0; o < CTRL_SZ; o += 16) {
      printf("%04x:", o);
      for (uint32_t k = 0; k < 16 && o + k < CTRL_SZ; k++) printf(" %02x", blk[o + k]);
      printf("\n");
    }
  }

  printf("\n=== MEASURE_FREQ sweep ===\n");
  const struct { uint32_t mask; const char *name; } doms[] = {
    {0x1, "GPC"}, {0x2, "XBAR"}, {0x4, "SYS"}, {0x8, "HUB"}, {0x10, "MCLK"},
    {0x20, "?"}, {0x40, "DISP"}, {0x80, "?"}, {0x100, "?"}, {0x100000, "NVD"},
  };
  for (unsigned i = 0; i < sizeof(doms)/sizeof(doms[0]); i++) {
    uint32_t khz = 0, mst = 0;
    measure(ctl, client, subdev, doms[i].mask, &khz, &mst);
    printf("  %-5s mask=0x%06x status=0x%08x khz=%u\n", doms[i].name, doms[i].mask, mst, khz);
  }
  return 0;
}
