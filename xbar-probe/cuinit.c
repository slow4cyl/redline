#include <cuda.h>
#include <stdio.h>
int main(void) {
  CUresult r = cuInit(0);
  printf("cuInit=%d (%s)\n", r, cuGetErrorString(r, &(const char*){0}) , "");
  int n = -1;
  CUresult r2 = cuDeviceGetCount(&n);
  printf("cuDeviceGetCount=%d n=%d\n", r2, n);
  if (n > 0) {
    CUdevice d; r2 = cuDeviceGet(&d, 0);
    char name[128] = {0}; cuDeviceGetName(name, sizeof(name), d);
    int cc = 0; cuDeviceGetAttribute(&cc, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, d);
    printf("dev0=%d %s cc=%d\n", r2, name, cc);
  }
  return 0;
}
