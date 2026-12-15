/* Third-person FOV uses the otherwise hidden Radio Volume row's own uint.
 * Its descriptor is in Camera, range 30..400 percent, with no radio callback. fov.txt
 * remains the source of truth, including live edits from FTP. */
static int g_tpfov_last = -1;
static int tpfov_save(int pct) {
    char in[8192], out[8256];
    size_t n = 0, o = 0; int found = 0;
    FILE *f = fopen(FOVCFG, "r");
    if (f) {
        n = fread(in, 1, sizeof in - 1, f);
        if (!feof(f)) { fclose(f); return -1; }
        fclose(f);
    }
    in[n] = 0;
    for (char *line = in; *line; ) {
        char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) + 1 : strlen(line);
        char *key = line; while (*key == ' ' || *key == '\t') key++;
        if (*key != '#' && keyis(key, "fov") && strchr(key, '=')) {
            if (!found) o += (size_t)snprintf(out + o, sizeof out - o, "fov=%d\n", pct);
            found = 1;
        } else {
            if (o + len >= sizeof out) return -1;
            memcpy(out + o, line, len); o += len;
        }
        line += len;
    }
    if (!found) {
        if (o && out[o - 1] != '\n') out[o++] = '\n';
        o += (size_t)snprintf(out + o, sizeof out - o, "fov=%d\n", pct);
    }
    /* Atomic replacement: leave the old configuration intact on write error. */
    f = fopen(FOVCFG ".tmp", "w");
    if (!f) return -1;
    int failed = fwrite(out, 1, o, f) != o;
    if (fclose(f)) failed = 1;
    if (failed || rename(FOVCFG ".tmp", FOVCFG)) return -1;
    return 0;
}
static void tpfov_tick(int *pct) {
    if (!g_game || !g_cave || !row_here(OWNTOG_TITLE_10, joaat_l("vip_radio_vol"))) {
        g_tpfov_last = -1;
        return;
    }
    uint32_t value = 0;
    if (g_tpfov_last < 0) {
        value = (uint32_t)fov_clamp(*pct);
        if (!phys_rw(g_base + OWNTOG_VAL_10, &value, 4, 1)) g_tpfov_last = (int)value;
        return;
    }
    if (phys_rw(g_base + OWNTOG_VAL_10, &value, 4, 0)) return;
    if (value < 30 || value > 400) {
        value = (uint32_t)g_tpfov_last;
        phys_rw(g_base + OWNTOG_VAL_10, &value, 4, 1);
        return;
    }
    if ((int)value != g_tpfov_last) {
        int wanted = (int)value;
        if (tpfov_save(wanted)) {
            value = (uint32_t)g_tpfov_last;
            phys_rw(g_base + OWNTOG_VAL_10, &value, 4, 1);
            lg("Third person FOV row: config write failed; value restored");
            return;
        }
        g_tpfov_last = (int)value; *pct = wanted;
        lg("Third person FOV row: %d%%", wanted);
    } else if (*pct != g_mem_t) {
        /* An external fov.txt edit updates the slider without changing it. */
        value = (uint32_t)fov_clamp(*pct);
        if (!phys_rw(g_base + OWNTOG_VAL_10, &value, 4, 1)) g_tpfov_last = (int)value;
    }
}
