#include <CL/cl.h>
#include <stdio.h>
#include <string.h>
int main(void) {
  cl_platform_id p; cl_device_id d; char e[32768];
  clGetPlatformIDs(1, &p, NULL); clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, NULL);
  clGetDeviceInfo(d, CL_DEVICE_EXTENSIONS, sizeof e, e, NULL);
  for (char *t = strtok(e, " "); t; t = strtok(NULL, " ")) { printf("EXT %s\n", t); fflush(stdout); }
  return 0;
}
