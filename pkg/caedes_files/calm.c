// Puts the process that reads the user's folders behind everything else. From
// src/file-indexer/src/background-thread-linux.cpp by the Vicinae contributors, GPL-3.0.
#define _GNU_SOURCE
#include <stdint.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

enum { WHO_PROCESS = 1, CLASS_IDLE = 3, CLASS_SHIFT = 13 };

// `seconds`: whatever goes wrong, the process ends after that long.
void cae_files_calm(uint32_t seconds) {
  if (setpriority(PRIO_PROCESS, 0, 19)) {}
  if (syscall(SYS_ioprio_set, WHO_PROCESS, 0, CLASS_IDLE << CLASS_SHIFT)) {}
  alarm(seconds);
}
