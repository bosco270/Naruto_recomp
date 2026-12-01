/* Stand-in for ps2run used by tests/test_flow.py. It contains no game code.
 * It checks what the launcher passes and imitates the engine's log lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char** argv) {
    int pal = 0, disc = 0, frames = 0, hang = 0;
    /* The launcher filters the environment, so the test asks for a hang with
     * a marker file next to this executable. */
    char marker[4096];
    snprintf(marker, sizeof marker, "%s", argv[0]);
    char* slash = strrchr(marker, '/');
    char* back = strrchr(marker, '\\');
    if (back && (!slash || back > slash)) slash = back;
    if (slash) {
        snprintf(slash + 1, sizeof marker - (size_t)(slash + 1 - marker), "hang");
        FILE* f = fopen(marker, "rb");
        if (f) { hang = 1; fclose(f); }
    }
    for (int i = 1; i < argc; ++i) {
        printf("arg[%d]=%s\n", i, argv[i]);
        if (!strcmp(argv[i], "--pal")) pal = 1;
        if (!strcmp(argv[i], "--disc")) disc = 1;
        if (!strcmp(argv[i], "--frames")) frames = 1;
    }
    const char* pacing = getenv("PS2_PACING");
    const char* leaked = getenv("NNL_TEST_SECRET");
    printf("pacing=%s leaked=%s hidden=%s\n", pacing ? pacing : "-", leaked ? "yes" : "no",
           getenv("PS2_TEST_WINDOW_HIDDEN") ? "yes" : "no");
    fflush(stdout);
    if (!pal || !disc || !pacing || strcmp(pacing, "original") || leaked) return 3;
    if (hang) for (;;) {}
    if (frames) puts("frame limit reached");
    else puts("window closed");
    return 0;
}
