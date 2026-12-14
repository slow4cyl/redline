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
#define NV_ESC_RM_FREE 0x29
#define NV_ESC_RM_CONTROL 0x2a
#define NV_ESC_RM_ALLOC 0x2b
#define NV01_ROOT 0x00000000U
#define NV01_DEVICE_0 0x00000080U
#define NV20_SUBDEVICE_0 0x00002080U
#define CTRL_SZ 1980U
#define GET_CTRL 0x2080901bU
#define SET_CTRL 0x2080d01cU
#define MEASURE 0x20809006U

typedef uint32_t NvHandle;
typedef struct { int ctl_fd; } nv_ioctl_register_fd_t;
typedef struct { NvHandle hRoot; NvHandle hObjectParent; NvHandle hObjectOld; uint32_t status; } NVOS00_PARAMETERS;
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
  if (ioctl(fd, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_CONTROL, NVOS54_PARAMETERS), &c) < 0) { printf("cmd 0x%08x ERRNO %s\n", cmd, strerror(errno)); return 0xffffffffU; }
  return c.status;
}
static void measure(int fd, NvHandle c, NvHandle o, uint32_t mask, uint32_t *khz) {
  uint8_t b[8]; uint32_t p[2] = { mask, 0U }; memcpy(b, p, 8);
  uint32_t st = send_ctrl(fd, c, o, MEASURE, b, 8U);
  *khz = 0;
  if (st == 0) memcpy(khz, b + 4, 4);
}
static void print_measures(int fd, NvHandle c, NvHandle o) {
  uint32_t g, x, s, n;
  measure(fd, c, o, 0x1U, &g); measure(fd, c, o, 0x2U, &x);
  measure(fd, c, o, 0x4U, &s); measure(fd, c, o, 0x100000U, &n);
  printf("MEASURE GPC=%.1f MHz XBAR=%.1f MHz SYS=%.1f MHz NVD=%.1f MHz\n",
         g / 1000.0, x / 1000.0, s / 1000.0, n / 1000.0);
}

int main(int argc, char **argv) {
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

  static uint8_t base[CTRL_SZ], tst[CTRL_SZ], rb[CTRL_SZ];
  uint32_t mask = 0xffU;
  memset(base, 0, CTRL_SZ);
  memcpy(base + 4, &mask, 4);
  uint32_t st = send_ctrl(ctl, client, subdev, GET_CTRL, base, CTRL_SZ);
  printf("GET1 status=0x%08x\n", st);

  int recs = 0, markers = 0, dirty = 0;
  for (int r = 0; r < 32; ++r) {
    const uint8_t *rec = base + 60 + 60 * (uint32_t)r;
    uint32_t w0; memcpy(&w0, rec, 4);
    if (w0 != 0) recs++;
    if (w0 == 0x1010U) markers++;
    for (uint32_t o = 4; o < 60; o += 4) { int32_t v; memcpy(&v, rec + o, 4); if (v != 0) dirty++; }
  }
  printf("records non-zero: %d | markers 0x1010: %d | nonzero words beyond word0: %d\n", recs, markers, dirty);
  print_measures(ctl, client, subdev);

  if (argc < 6) { printf("measure-only mode (no writes)\n"); goto out; }

  int rec = atoi(argv[1]);
  uint32_t off1 = (uint32_t)strtol(argv[2], NULL, 0);
  int32_t val1 = (int32_t)strtol(argv[3], NULL, 0);
  uint32_t off2 = (uint32_t)strtol(argv[4], NULL, 0);
  int32_t val2 = (int32_t)strtol(argv[5], NULL, 0);
  if (rec < 0 || rec > 31 || off1 > 56 || off2 > 56) { printf("bad args\n"); goto out; }

  memcpy(tst, base, CTRL_SZ);
  memcpy(tst + 60 + 60 * (uint32_t)rec + off1, &val1, 4);
  memcpy(tst + 60 + 60 * (uint32_t)rec + off2, &val2, 4);
  uint32_t sts = send_ctrl(ctl, client, subdev, SET_CTRL, tst, CTRL_SZ);
  printf("SET rec%d [+%u]=%d [+%u]=%d -> status=0x%08x\n", rec, off1, val1, off2, val2, sts);
  if (sts == 0x65U || sts == 0x55U) printf("*** GSP TIMEOUT/NOT_READY - STOP WRITING ***\n");

  memcpy(rb, base, CTRL_SZ);
  uint32_t stg = send_ctrl(ctl, client, subdev, GET_CTRL, rb, CTRL_SZ);
  printf("GET2 status=0x%08x\n", stg);
  int changed = 0;
  for (uint32_t i = 0; i + 4 <= CTRL_SZ; i += 4) {
    int32_t a, b2; memcpy(&a, base + i, 4); memcpy(&b2, rb + i, 4);
    if (a != b2 && i != 4U) { printf("  diff [+%u] %d -> %d\n", i, a, b2); changed = 1; }
  }
  if (!changed) printf("  (no readback change)\n");
  print_measures(ctl, client, subdev);

  uint32_t str = send_ctrl(ctl, client, subdev, SET_CTRL, base, CTRL_SZ);
  printf("RESTORE status=0x%08x\n", str);
  memset(rb, 0, CTRL_SZ);
  memcpy(rb + 4, &mask, 4);
  send_ctrl(ctl, client, subdev, GET_CTRL, rb, CTRL_SZ);
  printf("restore verify: %s\n", memcmp(rb, base, CTRL_SZ) == 0 ? "CLEAN" : "MISMATCH");

out:
  {
    NVOS00_PARAMETERS fp = { .hRoot = client, .hObjectOld = client };
    ioctl(ctl, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_FREE, NVOS00_PARAMETERS), &fp);
  }
  close(ctl); close(card);
  return 0;
}
