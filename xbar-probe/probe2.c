// Differential probe v2 for 620-gen CLK_DOMAINS control records.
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
#define GET_CTRL_CMD 0x2080901bU
#define SET_CTRL_CMD 0x2080d01cU
#define MEASURE_CMD 0x20809006U

typedef uint32_t NvHandle;
typedef struct { int ctl_fd; } nv_ioctl_register_fd_t;
typedef struct { NvHandle hRoot; NvHandle hObjectParent; NvHandle hObjectNew; uint32_t hClass; uint64_t pAllocParms __attribute__((aligned(8))); uint32_t paramsSize; uint32_t status; } NVOS21_PARAMETERS;
typedef struct { NvHandle hClient; NvHandle hObject; uint32_t cmd; uint32_t flags; uint64_t params __attribute__((aligned(8))); uint32_t paramsSize; uint32_t status; } NVOS54_PARAMETERS;
typedef struct { uint32_t deviceId; NvHandle hClientShare; NvHandle hTargetClient; NvHandle hTargetDevice; uint32_t flags; uint64_t vaSpaceSize __attribute__((aligned(8))); uint64_t vaStartInternal __attribute__((aligned(8))); uint64_t vaLimitInternal __attribute__((aligned(8))); uint32_t vaMode; } NV0080_ALLOC_PARAMETERS;
typedef struct { uint32_t subDeviceId; } NV2080_ALLOC_PARAMETERS;

static int g_ctl, g_client, g_subdev;
static uint8_t baseline[CTRL_SZ];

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
static uint32_t get_ctrl(uint8_t *b, uint32_t mask) {
  memset(b, 0, CTRL_SZ);
  memcpy(b + 4, &mask, 4);
  return send_ctrl(GET_CTRL_CMD, b, CTRL_SZ);
}
static int32_t rd32(const uint8_t *b, uint32_t o) { int32_t v; memcpy(&v, b + o, 4); return v; }
static void wr32(uint8_t *b, uint32_t o, int32_t v) { memcpy(b + o, &v, 4); }
static uint32_t measure(uint32_t mask) {
  uint32_t p[2] = { mask, 0U };
  uint32_t st = send_ctrl(MEASURE_CMD, p, 8U);
  return st == 0 ? p[1] : 0xffffffffU;
}
static void state(const char *tag) {
  printf("  %s: GPC=%u XBAR=%u SYS=%u NVD=%u\n", tag, measure(0x1), measure(0x2), measure(0x4), measure(0x100000));
}
static int restore(void) {
  static uint8_t b[CTRL_SZ], rb[CTRL_SZ];
  memcpy(b, baseline, CTRL_SZ);
  uint32_t st = send_ctrl(SET_CTRL_CMD, b, CTRL_SZ);
  uint32_t gst = get_ctrl(rb, 0xff);
  int clean = (memcmp(rb, baseline, CTRL_SZ) == 0);
  printf("  RESTORE status=0x%08x get=0x%08x verify=%s\n", st, gst, clean ? "CLEAN" : "MISMATCH");
  return clean ? 0 : -1;
}
static void dump_records(const char *tag, const uint8_t *b, int maxrec) {
  printf("%s header:", tag);
  for (uint32_t o = 0; o < 60; o += 4) printf(" %u", rd32(b, o));
  printf("\n");
  for (int r = 0; r < maxrec; r++) {
    uint32_t base = 60 + 60 * r;
    int nz = 0;
    for (uint32_t o = 0; o + 4 <= 60; o += 4) if (rd32(b, base + o)) { nz = 1; break; }
    printf("  rec%d%s:", r, nz ? "" : " (empty)");
    if (nz) for (uint32_t o = 0; o + 4 <= 60; o += 4) printf(" %d", rd32(b, base + o));
    printf("\n");
  }
}

struct mod { int off; int32_t val; };
static int attempt_ex(const char *desc, int rec, const struct mod *mods, int nmods,
                      int mask_off, uint32_t mask_val) {
  static uint8_t t[CTRL_SZ], rb[CTRL_SZ];
  memcpy(t, baseline, CTRL_SZ);
  for (int i = 0; i < nmods; i++) wr32(t, 60 + 60 * rec + mods[i].off, mods[i].val);
  memcpy(t + mask_off, &mask_val, 4);
  printf("\n[%s] rec%d mask@+%d=0x%x\n", desc, rec, mask_off, mask_val);
  uint32_t st = send_ctrl(SET_CTRL_CMD, t, CTRL_SZ);
  printf("  SET status=0x%08x\n", st);
  if (st != 0) return -1;
  usleep(250000);
  uint32_t gst = get_ctrl(rb, 0xff);
  printf("  GET status=0x%08x\n", gst);
  printf("  rec%d readback:", rec);
  for (uint32_t o = 0; o + 4 <= 60; o += 4) printf(" +%02x=%d", o, rd32(rb, 60 + 60 * rec + o));
  printf("\n");
  state("after");
  return restore();
}

int main(int argc, char **argv) {
  int mode = argc > 1 ? atoi(argv[1]) : 0;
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

  uint32_t st = get_ctrl(baseline, 0xff);
  printf("baseline GET status=0x%08x\n", st);
  if (st != 0) return 1;
  state("baseline");

  if (mode == 0) {
    static uint8_t b[CTRL_SZ];
    const uint32_t masks[] = {0x2, 0x8, 0x10};
    for (int i = 0; i < 3; i++) {
      uint32_t g = get_ctrl(b, masks[i]);
      char tag[64]; snprintf(tag, sizeof(tag), "GET mask=0x%x status=0x%x", masks[i], g);
      dump_records(tag, b, 5);
    }
  } else if (mode == 1) {
    // R610-layout hypotheses under load, full mask at +4
    struct mod m1[] = {{0x08, 0}, {0x0c, 60000}};
    attempt_ex("A: mode+0x08=0 freq+0x0c=60000", 1, m1, 2, 4, 0xff);
    struct mod m2[] = {{0x08, 1}, {0x0c, 60000}};
    attempt_ex("B: mode+0x08=1 freq+0x0c=60000", 1, m2, 2, 4, 0xff);
    struct mod m3[] = {{0x04, 1}, {0x08, 60000}};
    attempt_ex("C: mode+0x04=1 freq+0x08=60000", 1, m3, 2, 4, 0xff);
    struct mod m4[] = {{0x08, 60000}};
    attempt_ex("D: +0x08=60000 only", 1, m4, 1, 4, 0xff);
    struct mod m5[] = {{0x0c, 60000}};
    attempt_ex("E: +0x0c=60000 only", 1, m5, 1, 4, 0xff);
  } else if (mode == 2) {
    // mask placement experiments for the same write
    struct mod m[] = {{0x0c, 60000}};
    attempt_ex("F: objMask@+0=0x2", 1, m, 1, 0, 0x2);
    attempt_ex("G: objMask@+0=0x2 prog@+4=0x2", 1, m, 1, 0, 0x2);
  } else if (mode == 3) {
    // +0x04 write under different masks (repeat of old success)
    struct mod m[] = {{0x04, 60000}};
    attempt_ex("H: +0x04=60000 mask@+4=0xff", 1, m, 1, 4, 0xff);
    attempt_ex("I: +0x04=60000 mask@+4=0x2", 1, m, 1, 4, 0x2);
    attempt_ex("J: +0x04=60000 mask@+0=0x2", 1, m, 1, 0, 0x2);
  } else if (mode == 4) {
    // test clock effect of writing every word to 60000 with full mask, one word at a time
    const int fields[] = {0x04,0x08,0x0c,0x10,0x14,0x18,0x1c,0x20,0x24,0x28,0x2c,0x30,0x34,0x38};
    for (unsigned i = 0; i < sizeof(fields)/sizeof(fields[0]); i++) {
      struct mod m[] = {{fields[i], 60000}};
      attempt_ex("K: single-field +60000", 1, m, 1, 4, 0xff);
    }
  }
  return 0;
}
