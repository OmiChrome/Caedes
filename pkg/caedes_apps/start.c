// Starts a program that outlives us: two forks and a new session, so that it is nobody's child, and
// a systemd scope of its own when there is a systemd user instance. What to run is decided in Blood.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/close_range.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

// The panel waits while a program starts, so everything here together ends within about a second:
// asking systemd, seeing the scope appear, and hearing from the program that it runs.
enum { BUS_MS = 600, SCOPE_MS = 100, EXEC_MS = 300 };

static char token[512];

// Kept until the next start, which hands it to the program.
void cae_apps_token(const uint8_t *s, size_t n) {
  token[0] = 0;
  if (n >= sizeof token || memchr(s, 0, n)) return;
  memcpy(token, s, n);
  token[n] = 0;
}

static char *text(const uint8_t *s, size_t n) {
  char *t = malloc(n + 1);
  if (t) { memcpy(t, s, n); t[n] = 0; }
  return t;
}

// What our own service or our own start put in the environment and must not pass on.
static int ours(const char *e) {
  static const char *const names[] = {"XDG_ACTIVATION_TOKEN", "DESKTOP_STARTUP_ID", "INVOCATION_ID", "JOURNAL_STREAM",
    "NOTIFY_SOCKET", "LISTEN_FDS", "LISTEN_PID", "LISTEN_FDNAMES", "MANAGERPID", "MANAGERPIDFDID", "SYSTEMD_EXEC_PID",
    "WATCHDOG_PID", "WATCHDOG_USEC", "MEMORY_PRESSURE_WATCH", "MEMORY_PRESSURE_WRITE"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    size_t n = strlen(names[i]);
    if (!strncmp(e, names[i], n) && e[n] == '=') return 1;
  }
  return 0;
}

// Default signals, nothing on the standard streams, and no descriptor of ours after exec.
static void clean(void) {
  struct sigaction dfl = {.sa_handler = SIG_DFL};
  for (int s = 1; s < NSIG; s++) sigaction(s, &dfl, NULL);
  sigset_t none;
  sigemptyset(&none);
  sigprocmask(SIG_SETMASK, &none, NULL);
  int nul = open("/dev/null", O_RDWR);
  for (int i = 0; i < 3 && nul >= 0; i++) dup2(nul, i);
  if (close_range(3, ~0u, CLOSE_RANGE_CLOEXEC))
    for (int i = 3; i < 4096; i++) fcntl(i, F_SETFD, FD_CLOEXEC);
}

static int has_systemd(void) {
  const char *run = getenv("XDG_RUNTIME_DIR");
  struct sockaddr_un a = {.sun_family = AF_UNIX};
  if (!run || snprintf(a.sun_path, sizeof a.sun_path, "%s/systemd/private", run) >= (int)sizeof a.sun_path) return 0;
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  int ok = fd >= 0 && !connect(fd, (struct sockaddr *)&a, sizeof a);  // a file left behind does not answer, a stuck systemd has a full queue
  if (fd >= 0) close(fd);
  return ok;
}

// Move `pid` into a scope of its own and wait until it is there. Every failure is harmless: the program
// then stays in our control group. `busctl` and the wait are both limited in time.
static void scope(pid_t pid, const char *prefix) {
  char unit[256], id[16], path[64], groups[4096];
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  snprintf(unit, sizeof unit, "%s-%lx%x.scope", prefix, (unsigned long)(t.tv_sec * 1000 + t.tv_nsec / 1000000), (unsigned)pid);
  snprintf(id, sizeof id, "%d", pid);
  pid_t bus = fork();
  if (!bus) {
    clean();
    setitimer(ITIMER_REAL, &(struct itimerval){.it_value.tv_usec = BUS_MS * 1000}, NULL);  // lives on in busctl
    execlp("busctl", "busctl", "--user", "--quiet", "call", "org.freedesktop.systemd1", "/org/freedesktop/systemd1",
           "org.freedesktop.systemd1.Manager", "StartTransientUnit", "ssa(sv)a(sa(sv))", unit, "fail", "3", "PIDs", "au", "1", id,
           "Slice", "s", "app.slice", "CollectMode", "s", "inactive-or-failed", "0", (char *)NULL);
    _exit(127);
  }
  int st = 0;
  if (bus < 0 || waitpid(bus, &st, 0) != bus || st) return;
  snprintf(path, sizeof path, "/proc/%d/cgroup", pid);
  for (int i = 0; i < SCOPE_MS; i++) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? -1 : read(fd, groups, sizeof groups - 1);
    if (fd >= 0) close(fd);
    if (n <= 0) return;
    groups[n] = 0;
    if (strstr(groups, unit)) return;
    nanosleep(&(struct timespec){.tv_nsec = 1000000}, NULL);
  }
}

// `args` holds the arguments, each ended by a zero byte. `unit` is the scope's name without its unique
// end, empty for no scope. Returns 0 once the program runs, else the errno that stopped it.
int32_t cae_apps_start(const uint8_t *file, size_t fn, const uint8_t *args, size_t an, const uint8_t *dir, size_t dn,
                       const uint8_t *unit, size_t un) {
  size_t argc = 0, envc = 0, k = 0, e = 0;
  for (size_t i = 0; i < an; i++) argc += !args[i];
  while (environ && environ[envc]) envc++;
  char *path = text(file, fn), *all = text(args, an), *cwd = text(dir, dn), *name = text(unit, un);
  char **argv = calloc(argc + 1, sizeof *argv), **env = calloc(envc + 3, sizeof *env);
  char activation[sizeof token + 32], startup[sizeof token + 32];
  int err[2] = {-1, -1}, gate[2] = {-1, -1}, code = ENOMEM;
  sigset_t every, before;
  if (!path || !all || !cwd || !name || !argv || !env) goto out;
  for (size_t i = 0; k < argc; i += strlen(all + i) + 1) argv[k++] = all + i;
  for (size_t i = 0; i < envc; i++) if (!ours(environ[i])) env[e++] = environ[i];
  if (token[0]) {
    snprintf(activation, sizeof activation, "XDG_ACTIVATION_TOKEN=%s", token);
    snprintf(startup, sizeof startup, "DESKTOP_STARTUP_ID=%s", token);
    env[e++] = activation;
    env[e++] = startup;
    token[0] = 0;  // good for one program
  }
  const char *home = getenv("HOME");
  if (pipe2(err, O_CLOEXEC) || pipe2(gate, O_CLOEXEC)) { code = errno; goto out; }
  // No handler of ours may run in the children.
  sigfillset(&every);
  sigprocmask(SIG_SETMASK, &every, &before);
  pid_t middle = fork();
  if (!middle) {
    setsid();
    pid_t app = fork();
    if (!app) {
      char go;
      close(gate[1]);
      clean();
      while (read(gate[0], &go, 1) < 0 && errno == EINTR) {}
      if ((!cwd[0] || chdir(cwd)) && (!home || chdir(home)) && chdir("/")) {}
      execve(path, argv, env);
      code = errno;
      if (write(err[1], &code, sizeof code)) {}
      _exit(127);
    }
    if (app < 0) {
      code = errno;
      if (write(err[1], &code, sizeof code)) {}
      _exit(1);
    }
    close(err[1]);
    if (name[0] && has_systemd()) scope(app, name);
    _exit(0);  // which opens the gate
  }
  code = middle < 0 ? errno : 0;
  sigprocmask(SIG_SETMASK, &before, NULL);
  close(gate[0]); close(gate[1]); close(err[1]);
  gate[0] = gate[1] = err[1] = -1;
  if (middle > 0) {
    int got;
    ssize_t n;
    while (waitpid(middle, NULL, 0) < 0 && errno == EINTR) {}
    // No answer in time means that the disk is slow, not that the program is broken.
    if (poll(&(struct pollfd){err[0], POLLIN, 0}, 1, EXEC_MS) <= 0) goto out;
    while ((n = read(err[0], &got, sizeof got)) < 0 && errno == EINTR) {}
    if (n == sizeof got) code = got;
  }
out:
  for (int i = 0; i < 2; i++) { if (err[i] >= 0) close(err[i]); if (gate[i] >= 0) close(gate[i]); }
  free(path); free(all); free(cwd); free(name); free(argv); free(env);
  return code;
}
