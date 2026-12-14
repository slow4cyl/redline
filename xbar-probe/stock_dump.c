// Read-only dump for the stock NVIDIA 620 CLK_DOMAINS controls.
// 9019 GET_INFO 12336 B; 901b GET_CONTROL 2108 B (60-byte header + 32 x 64).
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
#define INFO_SZ 12336U
#define CTRL_SZ 2108U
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
  if (ioctl(fd, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_CONTROL, NVOS54_PARAMETERS), &c) < 0) return 0xffffffffU;
  return c.status;
}
static uint32_t rd32(const uint8_t *b, uint32_t o) { uint32_t v; memcpy(&v, b + o, 4); return v; }
static int32_t rdi32(const uint8_t *b, uint32_t o) { int32_t v; memcpy(&v, b + o, 4); return v; }

int main(void) {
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
  printf("9019 size=%u status=0x%08x header:", INFO_SZ, st);
  for (uint32_t o = 0; o < 48; o += 4) printf(" +%u=%u(0x%x)", o, rd32(info, o), rd32(info, o));
  printf("\n");
  if (st == 0) {
    for (int i = 0; i < 32; i++) {
      uint32_t base = 48 + i * 384;
      uint32_t w0 = rd32(info, base), w1 = rd32(info, base + 4);
      int nz = 0;
      for (uint32_t o = 0; o + 4 <= 384; o += 4) if (rd32(info, base + o)) { nz = 1; break; }
      if (nz) printf("entry[%2d] base=%u w0=0x%08x w1(domain)=0x%08x\n", i, base, w0, w1);
    }
  }

  static uint8_t blk[CTRL_SZ];
  memset(blk, 0, sizeof(blk));
  uint32_t mask = 0xffU;
  memcpy(blk + 4, &mask, 4);
  st = send_ctrl(ctl, client, subdev, GET_CTRL_CMD, blk, CTRL_SZ);
  printf("\n901b size=%u mask@+4=0x%x status=0x%08x header:", CTRL_SZ, mask, st);
  for (uint32_t o = 0; o < 60; o += 4) printf(" +%u=%u(0x%x)", o, rd32(blk, o), rd32(blk, o));
  printf("\n");
  if (st == 0) {
    for (int r = 0; r < 32; r++) {
      uint32_t base = 60 + 64 * r;
      int nz = 0;
      for (uint32_t o = 0; o + 4 <= 64; o += 4) if (rd32(blk, base + o)) { nz = 1; break; }
      if (!nz) continue;
      printf("rec[%2d] @+%4u:", r, base);
      for (uint32_t o = 0; o + 4 <= 64; o += 4) printf(" %d", rdi32(blk, base + o));
      printf("\n");
    }
  }

  printf("\nMEASURE:\n");
  const struct { uint32_t mask; const char *name; } doms[] = {
    {0x1, "GPC"}, {0x2, "XBAR"}, {0x4, "SYS"}, {0x8, "HUB"}, {0x10, "MCLK"},
    {0x40, "DISP"}, {0x100000, "NVD"},
  };
  for (unsigned i = 0; i < sizeof(doms)/sizeof(doms[0]); i++) {
    uint32_t p[2] = { doms[i].mask, 0 };
    uint32_t mst = send_ctrl(ctl, client, subdev, MEASURE_CMD, p, 8);
    printf("  %-5s status=0x%08x khz=%u\n", doms[i].name, mst, p[1]);
  }
  return 0;
}
