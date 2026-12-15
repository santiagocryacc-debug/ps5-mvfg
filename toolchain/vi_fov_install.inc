/* in_own(gV) defers this until own_ensure has allocated and executed a test in
 * VI-Patch's private block. Suspend the game while changing camera branches:
 * neither Sword's startup region nor a concurrently executing instruction is
 * used as a destination. Always resume, including a partial-write failure. */
static int fov_install_private(void) {
    if (kill(g_pid, SIGSTOP)) {
        lg("FOV: unable to suspend game; hooks left unchanged");
        return -1;
    }
    usleep(5000);
    struct pgroup group = { "FOV", 1, sizeof gV / sizeof gV[0], gV };
    int state = group_state(g_base, &group);
    int result = -1;
    if (state == S_DONE) result = 0;
    else if (state == S_ORIG) {
        result = apply_group(g_base, &group);
        if (result) {
            int reverted = lines_write(gV, group.n, 0);
            lg("FOV: failed write; original camera branches restored (rc %d)", reverted);
        }
    } else lg("FOV: camera sites occupied or unreadable; hooks left unchanged");
    int resumed = kill(g_pid, SIGCONT);
    if (resumed) lg("FOV: game resume failed");
    if (!result && !resumed) lg("FOV: private hooks installed after startup, game resumed");
    return result || resumed ? -1 : 0;
}
