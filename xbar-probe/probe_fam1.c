#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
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
static void dump_nonzero(const char *tag, const uint8_t *buf, uint32_t size, int maxlines) {
  printf("--- %s: non-zero i32 slots (max %d lines) ---\n", tag, maxlines);
  int n = 0;
  for (uint32_t off = 0; off + 4 <= size; off += 4) {
    int32_t v; memcpy(&v, buf + off, 4);
    if (v != 0 && n < maxlines) { printf("  [+%5u/0x%04x] = %11d (0x%08x)\n", off, off, v, (uint32_t)v); n++; }
  }
  if (n >= maxlines) printf("  ... truncated ...\n");
}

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
  printf("alloc chain OK (subdev=0x%x)\n", subdev);

  static uint8_t buf[12400];

  /* family 1, nvidia_rs table sizes: GET_INFO 10800, GET_CONTROL 1980 */
  memset(buf, 0, 10800);
  uint32_t st = send_ctrl(ctl, client, subdev, 0x20809019U, buf, 10800U);
  printf("9019 GET_INFO size=10800 -> status=0x%08x\n", st);
  if (st == 0) dump_nonzero("9019 response", buf, 10800, 80);

  memset(buf, 0, 1980);
  st = send_ctrl(ctl, client, subdev, 0x2080901bU, buf, 1980U);
  printf("901b GET_CONTROL size=1980 zeroed -> status=0x%08x\n", st);
  if (st == 0) dump_nonzero("901b response (zeroed in)", buf, 1980, 80);

  memset(buf, 0, 1980);
  uint32_t mask = 0x000000ffU;
  memcpy(buf + 4, &mask, 4);
  st = send_ctrl(ctl, client, subdev, 0x2080901bU, buf, 1980U);
  printf("901b GET_CONTROL size=1980 mask@+4=0xff -> status=0x%08x\n", st);
  if (st == 0) dump_nonzero("901b response (mask in)", buf, 1980, 80);

  NVOS00_PARAMETERS fp = { .hRoot = client, .hObjectOld = client };
  ioctl(ctl, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_FREE, NVOS00_PARAMETERS), &fp);
  close(ctl); close(card);
  return 0;
}
