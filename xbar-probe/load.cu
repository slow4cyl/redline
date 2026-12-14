// Sustained all-SM load generator for differential clock probes.
// Usage: ./load [seconds]
#include <cuda_runtime.h>
#include <stdio.h>
#include <stdlib.h>

__global__ void spin(unsigned long long cycles) {
  unsigned long long start = clock64();
  float a = (float)threadIdx.x + 1.0f, b = 1.0000001f, c = 0.0000001f;
  while (clock64() - start < cycles) {
    #pragma unroll 16
    for (int i = 0; i < 64; i++) {
      a = fmaf(a, b, c);
      b = fmaf(b, c, a);
      c = fmaf(c, a, b);
    }
    if (a == -1.0f) a = 0.5f;
  }
  if (a == 12345.0f) printf("x");
}

int main(int argc, char **argv) {
  int seconds = argc > 1 ? atoi(argv[1]) : 60;
  int dev = 0;
  cudaDeviceProp prop;
  cudaGetDeviceProperties(&prop, dev);
  printf("GPU: %s SMs=%d\n", prop.name, prop.multiProcessorCount);
  cudaSetDevice(dev);
  int blocks = prop.multiProcessorCount * 4;
  int threads = 256;
  // cycles are SM clocks; ~1.8 GHz * seconds is plenty, overshoot is harmless
  unsigned long long cycles = (unsigned long long)seconds * 2000000000ULL;
  spin<<<blocks, threads>>>(cycles);
  cudaDeviceSynchronize();
  printf("load done %s\n", cudaGetErrorString(cudaGetLastError()));
  return 0;
}
