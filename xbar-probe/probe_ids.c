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
  if (ioctl(fd, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_ALLOC, NVOS21_PARAMETERS), p) < 0) {
    fprintf(stderr, "ALLOC errno=%s\n", strerror(errno)); return -1;
  }
  if (p->status) { fprintf(stderr, "ALLOC status=0x%08x\n", p->status); return -1; }
  return 0;
}

static uint32_t send_ctrl(int fd, NvHandle client, NvHandle obj, uint32_t cmd, void *params, uint32_t size) {
  NVOS54_PARAMETERS c = { .hClient = client, .hObject = obj, .cmd = cmd, .params = (uintptr_t)params, .paramsSize = size };
  if (ioctl(fd, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_CONTROL, NVOS54_PARAMETERS), &c) < 0) {
    printf("  cmd 0x%08x size %u -> ERRNO %s\n", cmd, size, strerror(errno));
    return 0xffffffffU;
  }
  return c.status;
}

int main(void) {
  int ctl = open("/dev/nvidiactl", O_RDWR | O_CLOEXEC);
  int card = open("/dev/nvidia0", O_RDWR | O_CLOEXEC);
  if (ctl < 0 || card < 0) { perror("open"); return 1; }
  nv_ioctl_register_fd_t regfd = { .ctl_fd = ctl };
  if (ioctl(card, _IOWR(NV_IOCTL_MAGIC, NV_ESC_REGISTER_FD, nv_ioctl_register_fd_t), &regfd) < 0) {
    perror("register_fd"); return 1;
  }
  NVOS21_PARAMETERS root = { .hClass = NV01_ROOT };
  if (rm_alloc(ctl, &root)) return 1;
  NvHandle client = root.hObjectNew;
  printf("root alloc OK, client=0x%x\n", client);
  NV0080_ALLOC_PARAMETERS dp = { .deviceId = 0 };
  NVOS21_PARAMETERS dev = { .hRoot = client, .hObjectParent = client, .hClass = NV01_DEVICE_0, .pAllocParms = (uintptr_t)&dp, .paramsSize = sizeof(dp) };
  if (rm_alloc(ctl, &dev)) return 1;
  printf("device alloc OK\n");
  NV2080_ALLOC_PARAMETERS sp = { .subDeviceId = 0 };
  NVOS21_PARAMETERS sub = { .hRoot = client, .hObjectParent = dev.hObjectNew, .hClass = NV20_SUBDEVICE_0, .pAllocParms = (uintptr_t)&sp, .paramsSize = sizeof(sp) };
  if (rm_alloc(ctl, &sub)) return 1;
  printf("subdevice alloc OK, handle=0x%x\n", sub.hObjectNew);
  NvHandle subdev = sub.hObjectNew;

  static uint8_t buf[0x3100];
  struct { uint32_t cmd; uint32_t size; const char *name; } tests[] = {
    { 0xdeadbeefU, 8U, "unknown-control-baseline" },
    { 0x20809006U, 8U, "CLK_MEASURE_FREQ" },
    { 0x20809019U, 0x3030U, "CLK_DOMAINS_GET_INFO" },
    { 0x2080901bU, 0x83cU, "CLK_DOMAINS_GET_CONTROL" },
    { 0x2080d01cU, 0x83cU, "CLK_DOMAINS_SET_CONTROL" },
    { 0x20809029U, 904U, "gsp-9029 (nvdriver internal family)" },
    { 0x20809030U, 1544U, "gsp-9030" },
    { 0x2080d031U, 1544U, "gsp-d031" },
  };
  for (unsigned i = 0; i < sizeof(tests) / sizeof(tests[0]); ++i) {
    memset(buf, 0, sizeof(buf));
    if (tests[i].cmd == 0x20809006U) { uint32_t p[2] = { 2U, 0U }; memcpy(buf, p, 8); }
    if (tests[i].cmd == 0x2080d01cU) {
      uint32_t mask = 0x000000ffU;
      memcpy(buf + 4, &mask, 4);
      uint32_t stg = send_ctrl(ctl, client, subdev, 0x2080901bU, buf, 0x83cU);
      uint32_t sts = send_ctrl(ctl, client, subdev, 0x2080d01cU, buf, 0x83cU);
      printf("%-42s get=0x%08x set(same-buf)=0x%08x\n", tests[i].name, stg, sts);
      continue;
    }
    if (tests[i].cmd == 0x2080901bU) {
      uint32_t mask = 0x000000ffU;
      memcpy(buf + 4, &mask, 4);
    }
    uint32_t st = send_ctrl(ctl, client, subdev, tests[i].cmd, buf, tests[i].size);
    printf("%-42s cmd 0x%08x size %u -> status 0x%08x\n", tests[i].name, tests[i].cmd, tests[i].size, st);
  }

  NVOS00_PARAMETERS fp = { .hRoot = client, .hObjectOld = client };
  ioctl(ctl, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_FREE, NVOS00_PARAMETERS), &fp);
  close(ctl); close(card);
  return 0;
}
