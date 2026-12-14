// Stock NVIDIA 620 CLK_DOMAINS setter.
// Block: 2108 bytes = 60-byte header + 32 records x 64 bytes.
// Record fields: +0x08 mode, +0x0c freq kHz, +0x10 rail0 (NVVDD), +0x14 rail1 (MSVDD).
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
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
#define CTRL_SZ 2108U
#define GET_CTRL_CMD 0x2080901bU
#define SET_CTRL_CMD 0x2080d01cU
#define MEASURE_CMD 0x20809006U
#define HDR 60U
#define STRIDE 64U
#define REC(n) (HDR + STRIDE * (n))
#define F_MODE 0x08U
#define F_FREQ 0x0cU
#define F_RAIL0 0x10U
#define F_RAIL1 0x14U

typedef uint32_t NvHandle;
typedef struct { int ctl_fd; } nv_ioctl_register_fd_t;
typedef struct { NvHandle hRoot; NvHandle hObjectParent; NvHandle hObjectNew; uint32_t hClass; uint64_t pAllocParms __attribute__((aligned(8))); uint32_t paramsSize; uint32_t status; } NVOS21_PARAMETERS;
typedef struct { NvHandle hClient; NvHandle hObject; uint32_t cmd; uint32_t flags; uint64_t params __attribute__((aligned(8))); uint32_t paramsSize; uint32_t status; } NVOS54_PARAMETERS;
typedef struct { uint32_t deviceId; NvHandle hClientShare; NvHandle hTargetClient; NvHandle hTargetDevice; uint32_t flags; uint64_t vaSpaceSize __attribute__((aligned(8))); uint64_t vaStartInternal __attribute__((aligned(8))); uint64_t vaLimitInternal __attribute__((aligned(8))); uint32_t vaMode; } NV0080_ALLOC_PARAMETERS;
typedef struct { uint32_t subDeviceId; } NV2080_ALLOC_PARAMETERS;

static int g_ctl, g_client, g_subdev;

static int rm_alloc(int fd, NVOS21_PARAMETERS *p) {
  if (ioctl(fd, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_ALLOC, NVOS21_PARAMETERS), p) < 0) { fprintf(stderr, "ALLOC errno=%s\n", strerror(errno)); return -1; }
  if (p->status) { fprintf(stderr, "ALLOC status=0x%08x\n", p->status); return -1; }
  return 0;
}
static uint32_t send_ctrl(uint32_t cmd, void *params, uint32_t size) {
  NVOS54_PARAMETERS c = { .hClient = g_client, .hObject = g_subdev, .cmd = cmd, .params = (uintptr_t)params, .paramsSize = size };
  if (ioctl(g_ctl, _IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_CONTROL, NVOS54_PARAMETERS), &c) < 0) return 0xffffffffU;
  return c.status;
}
static uint32_t get_ctrl(uint8_t *b) {
  uint32_t mask = 0xffU;
  memset(b, 0, CTRL_SZ);
  memcpy(b + 4, &mask, 4);
  return send_ctrl(GET_CTRL_CMD, b, CTRL_SZ);
}
static int32_t rdi32(const uint8_t *b, uint32_t o) { int32_t v; memcpy(&v, b + o, 4); return v; }
static void wri32(uint8_t *b, uint32_t o, int32_t v) { memcpy(b + o, &v, 4); }
static uint32_t measure(uint32_t mask) {
  uint32_t p[2] = { mask, 0U };
  uint32_t st = send_ctrl(MEASURE_CMD, p, 8U);
  return st == 0 ? p[1] : 0xffffffffU;
}
static void print_rec(const char *tag, const uint8_t *b, int rec) {
  printf("%s rec%d: mode=%d freq=%d rail0=%d rail1=%d\n", tag, rec,
         rdi32(b, REC(rec) + F_MODE), rdi32(b, REC(rec) + F_FREQ),
         rdi32(b, REC(rec) + F_RAIL0), rdi32(b, REC(rec) + F_RAIL1));
}
static int rec_for(const char *name) {
  if (!strcmp(name, "gpc")) return 0;
  if (!strcmp(name, "xbar")) return 1;
  if (!strcmp(name, "mclk")) return 2;
  if (!strcmp(name, "sys")) return 3;
  if (!strcmp(name, "nvd")) return 4;
  return -1;
}

static int parse_i32(const char *arg, int32_t *value) {
  char *end;
  errno = 0;
  long parsed = strtol(arg, &end, 0);
  if (errno || end == arg || *end || parsed < INT32_MIN || parsed > INT32_MAX)
    return -1;
  *value = (int32_t)parsed;
  return 0;
}

int main(int argc, char **argv) {
  int read_memory = argc == 2 && !strcmp(argv[1], "--read-memory");
  int write_memory = argc == 3 && !strcmp(argv[1], "mclk");
  if (argc != 5 && !read_memory && !write_memory) {
    fprintf(stderr, "usage: %s <gpc|xbar|mclk|sys|nvd> <freq_khz> <rail0_uv> <rail1_uv>\n"
                    "       %s --read-memory | mclk <freq_khz>\n", argv[0], argv[0]);
    return 1;
  }
  int rec = rec_for(read_memory ? "mclk" : argv[1]);
  if (rec < 0) { fprintf(stderr, "unknown domain\n"); return 1; }
  int32_t freq = 0, rail0 = 0, rail1 = 0;
  if ((!read_memory && parse_i32(argv[2], &freq)) ||
      (argc == 5 && (parse_i32(argv[3], &rail0) || parse_i32(argv[4], &rail1)))) {
    fprintf(stderr, "invalid signed 32-bit offset\n");
    return 1;
  }

  if (!read_memory && geteuid() == 0) {
    int lock = open("/run/redline-clock-domains.lock", O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (lock < 0 || flock(lock, LOCK_EX) < 0) {
      perror("clock domain lock");
      return 1;
    }
    /* The process holds the lock through readback and releases it on exit. */
  }

  int ctl = open("/dev/nvidiactl", O_RDWR | O_CLOEXEC);
  int card = open("/dev/nvidia0", O_RDWR | O_CLOEXEC);
  if (ctl < 0 || card < 0) { perror("open"); return 1; }
  g_ctl = ctl;
  nv_ioctl_register_fd_t regfd = { .ctl_fd = ctl };
  if (ioctl(card, _IOWR(NV_IOCTL_MAGIC, NV_ESC_REGISTER_FD, nv_ioctl_register_fd_t), &regfd) < 0) { perror("register_fd"); return 1; }
  NVOS21_PARAMETERS root = { .hClass = NV01_ROOT };
  if (rm_alloc(ctl, &root)) return 1;
  g_client = root.hObjectNew;
  NV0080_ALLOC_PARAMETERS dp = { .deviceId = 0 };
  NVOS21_PARAMETERS dev = { .hRoot = g_client, .hObjectParent = g_client, .hClass = NV01_DEVICE_0, .pAllocParms = (uintptr_t)&dp, .paramsSize = sizeof(dp) };
  if (rm_alloc(ctl, &dev)) return 1;
  NV2080_ALLOC_PARAMETERS sp = { .subDeviceId = 0 };
  NVOS21_PARAMETERS sub = { .hRoot = g_client, .hObjectParent = dev.hObjectNew, .hClass = NV20_SUBDEVICE_0, .pAllocParms = (uintptr_t)&sp, .paramsSize = sizeof(sp) };
  if (rm_alloc(ctl, &sub)) return 1;
  g_subdev = sub.hObjectNew;

  static uint8_t before[CTRL_SZ], after[CTRL_SZ];
  uint32_t st = get_ctrl(before);
  if (st != 0) {
    fprintf(stderr, "baseline GET status=0x%08x\n", st);
    return 1;
  }
  if (read_memory || write_memory) {
    if (rdi32(before, REC(rec)) != 0x1010 || rdi32(before, REC(rec) + F_MODE) != 0) {
      fprintf(stderr, "unsupported MCLK control record\n");
      return 1;
    }
    if (read_memory) {
      printf("%d\n", rdi32(before, REC(rec) + F_FREQ));
      return 0;
    }
    rail0 = rdi32(before, REC(rec) + F_RAIL0);
    rail1 = rdi32(before, REC(rec) + F_RAIL1);
  }
  printf("baseline GET status=0x%08x\n", st);
  print_rec("baseline", before, rec);

  memcpy(after, before, CTRL_SZ);
  wri32(after, REC(rec) + F_MODE, 0);
  wri32(after, REC(rec) + F_FREQ, freq);
  wri32(after, REC(rec) + F_RAIL0, rail0);
  wri32(after, REC(rec) + F_RAIL1, rail1);
  if (write_memory && !memcmp(before, after, CTRL_SZ))
    return 0;

  uint8_t expected[CTRL_SZ];
  memcpy(expected, after, CTRL_SZ);
  st = send_ctrl(SET_CTRL_CMD, after, CTRL_SZ);
  printf("SET status=0x%08x\n", st);
  if (st != 0) return 1;

  st = get_ctrl(after);
  printf("readback GET status=0x%08x\n", st);
  if (st != 0) return 1;
  print_rec("readback", after, rec);
  if (memcmp(expected, after, CTRL_SZ) != 0) {
    fprintf(stderr, "readback differs from the requested control block\n");
    if (write_memory)
      return 1;
  }

  printf("measure: GPC=%u XBAR=%u SYS=%u NVD=%u MCLK=%u\n",
         measure(0x1), measure(0x2), measure(0x4), measure(0x100000), measure(0x10));
  return 0;
}
