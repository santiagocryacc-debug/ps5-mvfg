#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FOVCFG "fov-test.txt"
#define OWNTOG_TITLE_10 10
#define OWNTOG_VAL_10 20
static int g_game = 1, g_cave = 1, g_mem_t = 100, present = 1;
static uint64_t g_base;
static uint32_t slot;
static int fov_clamp(int v) { return v < 30 ? 30 : v > 400 ? 400 : v; }
static int row_here(uint32_t r, uint32_t k) { (void)r; (void)k; return present; }
static uint32_t joaat_l(const char *s) { (void)s; return 0; }
static int keyis(const char *s, const char *key) {
    size_t n = strlen(key);
    return !strncmp(s, key, n) && (s[n] == '=' || s[n] == ' ' || s[n] == '\t');
}
static int phys_rw(uint64_t a, void *p, size_t n, int write) {
    assert(a == OWNTOG_VAL_10 && n == 4);
    if (write) memcpy(&slot, p, n); else memcpy(p, &slot, n);
    return 0;
}
static void lg(const char *format, ...) { (void)format; }
#include "../vi_fov_runtime.inc"

static void config(const char *s) {
    FILE *f = fopen(FOVCFG, "w"); assert(f);
    assert(fputs(s, f) >= 0); assert(!fclose(f));
}
static void expect_config(const char *s) {
    char b[1024]; FILE *f = fopen(FOVCFG, "r"); assert(f);
    size_t n = fread(b, 1, sizeof b - 1, f); b[n] = 0; fclose(f);
    assert(!strcmp(b, s));
}
int main(void) {
    int pct = 100;
    config("# keep comments\nfov=100\n# keep other settings\nother=1\n");
    tpfov_tick(&pct); assert(slot == 100 && pct == 100);
    slot = 90; tpfov_tick(&pct); assert(pct == 90);
    expect_config("# keep comments\nfov=90\n# keep other settings\nother=1\n");
    g_tpfov_last = -1; slot = 0; g_mem_t = pct;
    tpfov_tick(&pct); assert(slot == 90);  /* next game restores the saved FOV */
    slot = 30; tpfov_tick(&pct); assert(pct == 30);
    slot = 400; tpfov_tick(&pct); assert(pct == 400);
    g_mem_t = pct;
    config("# live FTP edit\nfov=85\n"); pct = 85;
    tpfov_tick(&pct); assert(slot == 85 && g_tpfov_last == 85);
    expect_config("# live FTP edit\nfov=85\n");
    g_mem_t = pct;
    assert(!mkdir(FOVCFG ".tmp", 0700));
    slot = 80; tpfov_tick(&pct); assert(slot == 85 && pct == 85);
    expect_config("# live FTP edit\nfov=85\n");
    assert(!rmdir(FOVCFG ".tmp"));
    slot = 401; tpfov_tick(&pct); assert(slot == 85);
    slot = 0; tpfov_tick(&pct); assert(slot == 85);
    present = 0; tpfov_tick(&pct); assert(g_tpfov_last == -1);
    config("# no setting yet");
    assert(!tpfov_save(95)); expect_config("# no setting yet\nfov=95\n");
    config("fov=90\nfov=85\n");
    assert(!tpfov_save(100)); expect_config("fov=100\n");
    assert(!unlink(FOVCFG));
    puts("FOV runtime: persistence, live edits, limits and failed writes passed");
    return 0;
}
