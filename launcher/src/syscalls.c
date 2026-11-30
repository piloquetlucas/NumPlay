/* The few system calls the shared C library may reach (abort, from the C++ runtime's terminate, raises a
 * signal): there is no process to signal or end on the calculator, so they do nothing, and _exit waits. */
#include "np.h"

#if PLATFORM_DEVICE && !NP_SIMULATOR
int _getpid(void) { return 1; }
int _kill(int pid, int sig) {
  (void)pid;
  (void)sig;
  return -1;
}
void _exit(int status) {
  (void)status;
  for (;;) np_sleep(1000);
}
#endif
