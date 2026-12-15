#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#define SIGSTOP 17
#define SIGCONT 19
struct pline { int value; };
struct pgroup { const char *name; int def, n; const struct pline *l; };
static const struct pline gV[6];
enum { S_ORIG, S_DONE, S_MIXED, S_FAIL };
static int g_pid = 123;
static uint64_t g_base;
static int state, suspended, writes, rollbacks, stops, resumes, applied, fail_stop, fail_write;
static int kill(int pid, int signal) {
    assert(pid == g_pid);
    if (signal == SIGSTOP) { stops++; if (fail_stop) return -1; suspended = 1; }
    else { assert(signal == SIGCONT && suspended); resumes++; suspended = 0; }
    return 0;
}
static void usleep(unsigned value) { assert(suspended && value == 5000); }
static void lg(const char *format, ...) { (void)format; }
static int group_state(uint64_t base, const struct pgroup *g) {
    (void)base; assert(suspended && g->l == gV && g->n == 6); return state;
}
static int apply_group(uint64_t base, const struct pgroup *g) {
    (void)base; assert(suspended && g->l == gV); writes++; applied = 1; return fail_write ? -1 : 0;
}
static int lines_write(const struct pline *lines, int n, int on) {
    assert(suspended && lines == gV && n == 6 && on == 0); rollbacks++; applied = 0; return 0;
}
#include "../vi_fov_install.inc"
static void reset(void) {
    state = S_ORIG; suspended = writes = rollbacks = stops = resumes = applied = fail_stop = fail_write = 0;
}
int main(void) {
    reset(); assert(fov_install_private() == 0);
    assert(stops == 1 && resumes == 1 && writes == 1 && applied && !suspended);
    reset(); state = S_DONE; assert(fov_install_private() == 0);
    assert(!writes && resumes == 1 && !suspended);
    reset(); state = S_MIXED; assert(fov_install_private() == -1);
    assert(!writes && !rollbacks && resumes == 1 && !suspended);
    reset(); fail_write = 1; assert(fov_install_private() == -1);
    assert(writes == 1 && rollbacks == 1 && !applied && resumes == 1 && !suspended);
    reset(); fail_stop = 1; assert(fov_install_private() == -1);
    assert(!writes && !rollbacks && !resumes && !suspended);
    puts("FOV install: suspended writes, partial rollback, occupied hooks and unconditional resume passed");
    return 0;
}
