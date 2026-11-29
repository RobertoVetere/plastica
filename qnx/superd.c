/*
 * plastica-superd: creates the shared memory, starts every Plastica process in order and restarts any that dies.
 * The model store lives in shared memory owned by no worker, so a restarted inferd resumes with the model that was
 * active a millisecond before it died.
 */
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "plastica_sys.h"

extern char **environ;

typedef struct {
    const char *name;
    char *argv[4];
    pid_t pid;
    int prio;
} child;

static ps_shm *S;

static pid_t start(child *c) {
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    pid_t pid;
    if (posix_spawn(&pid, c->argv[0], NULL, &at, c->argv, environ) != 0) {
        fprintf(stderr, "superd: cannot start %s: %s\n", c->name, strerror(errno));
        return -1;
    }
    posix_spawnattr_destroy(&at);
    return pid;
}

int main(int argc, char **argv) {
    const char *bin = argc > 1 ? argv[1] : "/system/bin";
    shm_unlink(PS_SHM_NAME);
    S = ps_attach(1, 1);
    if (!S) { perror("superd: shm"); return 1; }
    memset(S, 0, sizeof *S);
    S->magic = PS_MAGIC;
    S->version = 1;
    S->boot_ns = ps_now_ns();
    atomic_store(&S->active_slot, -1);
    atomic_store(&S->shadow_slot, -1);
    atomic_store(&S->previous_slot, -1);
    ps_set_fifo(60);

    static char p[6][128];
    const char *names[] = {"plastica-guardiand", "plastica-plantd", "plastica-inferd", "plastica-learnd", "plastica-ctl"};
    child kids[5];
    for (int i = 0; i < 5; i++) {
        snprintf(p[i], sizeof p[i], "%s/%s", bin, names[i]);
        kids[i] = (child){names[i], {p[i], NULL}, -1, 0};
    }
    ps_event_log(S, PS_EV_INFO, 0, "superd: starting Plastica on QNX");
    for (int i = 0; i < 5; i++) {
        kids[i].pid = start(&kids[i]);
        if (i == 0) /* the guardian loads the model store before anyone may read it */
            for (int k = 0; k < 100 && atomic_load(&S->active_slot) < 0; k++) usleep(50000);
    }
    for (;;) {
        int status;
        pid_t dead = wait(&status);
        if (dead < 0) {
            if (errno != EINTR) sleep(1);
            continue;
        }
        for (int i = 0; i < 5; i++) {
            if (kids[i].pid != dead) continue;
            uint64_t t0 = ps_now_ns();
            kids[i].pid = start(&kids[i]);
            atomic_fetch_add(&S->restarts[i], 1);
            ps_event_log(S, PS_EV_RESTART, (uint32_t)i, "superd: %s died (%s %d), restarted as pid %d in %.2f ms",
                         kids[i].name, WIFSIGNALED(status) ? "signal" : "exit",
                         WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status), (int)kids[i].pid,
                         (ps_now_ns() - t0) / 1e6);
        }
    }
}
