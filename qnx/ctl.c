/*
 * plastica-ctl: the operator's door.
 *
 *  - Resource manager /dev/plastica: `cat /dev/plastica` prints the live state; `echo "teach" > /dev/plastica`
 *    runs a command. Commands: teach [honest|poison|mislabel|runaway|corrupt], rollback,
 *    scenario auto|normal|inner_race|ball|outer_race, hog on|off, kill inferd|learnd.
 *  - TCP 7777: one JSON line per 100 ms per client (state, new inference records, new events) for the dashboard;
 *    the client may send the same command lines back.
 *  - The noisy neighbour: "hog on" starts CPU-burning threads on every CPU at SCHED_FIFO 19: above the learner,
 *    below networking (io-sock, 21) and everything real-time. On a general-purpose OS this load slows everyone;
 *    here control, sensing and inference keep their timing, and only the learner waits.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/socket.h>
#include <sys/syspage.h>
#include <unistd.h>

#include "plastica_sys.h"

static ps_shm *S;
static pthread_mutex_t cmd_mtx = PTHREAD_MUTEX_INITIALIZER;

/* ------------------------------------------------------------------ commands */

static int send_to(const char *name, const char *text, char *out, size_t outsz) {
    int coid = name_open(name, 0);
    if (coid == -1) { snprintf(out, outsz, "%s not running", name); return -1; }
    ps_msg_cmd m = {PS_MSG_CMD, 0, ""};
    snprintf(m.text, sizeof m.text, "%s", text);
    ps_reply_cmd r;
    long e = MsgSend(coid, &m, sizeof m, &r, sizeof r);
    name_close(coid);
    if (e == -1) { snprintf(out, outsz, "%s: %s", name, strerror(errno)); return -1; }
    snprintf(out, outsz, "%s", r.text);
    return r.status;
}

static volatile int hog_on;
static volatile unsigned long sink;
static void *hog(void *arg) {
    (void)arg;
    for (;;) {
        if (hog_on) for (unsigned long i = 0; i < 2000000ul; i++) sink += i * 2654435761ul;
        else usleep(20000);
    }
    return NULL;
}

static void start_hogs(void) {
    static int started;
    if (started) return;
    started = 1;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&a, SCHED_FIFO);
    struct sched_param sp = {.sched_priority = 19};
    pthread_attr_setschedparam(&a, &sp);
    for (int i = 0; i < _syspage_ptr->num_cpu * 2; i++) {
        pthread_t t;
        pthread_create(&t, &a, hog, NULL);
    }
}

static int kill_server(const char *name, char *out, size_t outsz) {
    int coid = name_open(name, 0);
    if (coid == -1) { snprintf(out, outsz, "%s not running", name); return -1; }
    struct _server_info si;
    int r = ConnectServerInfo(0, coid, &si);
    name_close(coid);
    if (r != coid || si.pid <= 0) { snprintf(out, outsz, "cannot find %s", name); return -1; }
    kill(si.pid, SIGKILL);
    snprintf(out, outsz, "killed %s (pid %d)", name, (int)si.pid);
    return 0;
}

static int command(const char *line, char *out, size_t outsz) {
    char a[32] = "", b[32] = "";
    int k = sscanf(line, "%31s %31s", a, b);
    if (k < 1) { snprintf(out, outsz, "empty"); return -1; }
    pthread_mutex_lock(&cmd_mtx);
    int r = 0;
    if (strcmp(a, "teach") == 0 || strcmp(a, "rollback") == 0) {
        r = send_to(PS_GUARD_NAME, line, out, outsz);
        if (strcmp(a, "teach") == 0 && k == 2 && strcmp(b, "honest") != 0)
            ps_event_log(S, PS_EV_ATTACK, 0, "ATTACK: lesson '%s' sent to the device", b);
    } else if (strcmp(a, "scenario") == 0) {
        r = send_to(PS_PLANT_NAME, line, out, outsz);
    } else if (strcmp(a, "hog") == 0) {
        start_hogs();
        hog_on = strcmp(b, "on") == 0;
        atomic_store(&S->hog, hog_on);
        ps_event_log(S, PS_EV_ATTACK, 1, "ATTACK: noisy neighbour %s (%d threads burning every CPU at priority 19)",
                     hog_on ? "ON" : "off", _syspage_ptr->num_cpu * 2);
        snprintf(out, outsz, "hog %s", hog_on ? "on" : "off");
    } else if (strcmp(a, "kill") == 0) {
        const char *n = strcmp(b, "inferd") == 0 ? PS_INFER_NAME : strcmp(b, "learnd") == 0 ? PS_LEARN_NAME : NULL;
        if (!n) { snprintf(out, outsz, "kill inferd|learnd"); r = -1; }
        else {
            r = kill_server(n, out, outsz);
            if (r == 0) ps_event_log(S, PS_EV_ATTACK, 2, "ATTACK: %s", out);
        }
    } else {
        snprintf(out, outsz, "unknown command");
        r = -1;
    }
    pthread_mutex_unlock(&cmd_mtx);
    return r;
}

/* ------------------------------------------------------------------ JSON */

typedef struct { char *p; size_t n, cap; } buf;
static void put(buf *b, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(b->p + b->n, b->cap - b->n, fmt, ap);
    va_end(ap);
    if (w > 0) b->n += (size_t)w < b->cap - b->n ? (size_t)w : b->cap - b->n - 1;
}
static void put_str(buf *b, const char *s) {
    put(b, "\"");
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') put(b, "\\%c", *s);
        else if ((unsigned char)*s >= 32) put(b, "%c", *s);
    }
    put(b, "\"");
}
static void put_timing(buf *b, const char *name, ps_timing *t) {
    put(b, "\"%s\":{\"n\":%llu,\"miss\":%llu,\"last_us\":%u,\"max_us\":%u,\"max_late_us\":%u,\"p99_late_us\":%u,\"last_late_us\":%u}",
        name, (unsigned long long)atomic_load(&t->count), (unsigned long long)atomic_load(&t->misses),
        atomic_load(&t->last_us), atomic_load(&t->max_us), atomic_load(&t->max_late_us), atomic_load(&t->p99_us),
        atomic_load(&t->last_late_us));
}
static void put_model(buf *b, const char *key, int slot) {
    if (slot < 0) { put(b, "\"%s\":null", key); return; }
    const pl_model *m = &S->slot[slot];
    put(b, "\"%s\":{\"slot\":%d,\"gen\":%llu,\"parent\":%llu,\"mask\":%u,\"crc\":\"%08x\"}", key, slot,
        (unsigned long long)m->generation, (unsigned long long)m->parent, m->class_mask, m->crc);
}

static void state_json(buf *b, uint64_t *rec_from, uint64_t *ev_from) {
    put(b, "{\"t\":%.3f,", (ps_now_ns() - S->boot_ns) / 1e9);
    put_model(b, "active", atomic_load(&S->active_slot));
    put(b, ",");
    put_model(b, "shadow", atomic_load(&S->shadow_slot));
    put(b, ",");
    put_model(b, "previous", atomic_load(&S->previous_slot));
    put(b, ",");
    put_timing(b, "ctl", &S->t_ctl);
    put(b, ",");
    put_timing(b, "sensor", &S->t_sensor);
    put(b, ",");
    put_timing(b, "infer", &S->t_infer);
    put(b, ",\"rpm\":%u,\"scenario\":%d,\"hog\":%d,\"joints\":[", atomic_load(&S->joint_rpm),
        atomic_load(&S->scenario), atomic_load(&S->hog));
    for (int j = 0; j < 6; j++) put(b, "%s%.4f", j ? "," : "", S->joint_pos[j]);
    put(b, "],\"restarts\":[");
    for (int i = 0; i < 5; i++) put(b, "%s%u", i ? "," : "", atomic_load(&S->restarts[i]));
    put(b, "],\"learn\":{\"state\":%d,\"step\":%d,\"steps\":%d,\"attempt\":%d,\"folds_done\":%d,\"folds\":%d,"
           "\"cpu_us\":%u,\"wall_ms\":%u,\"shadow_left\":%d,\"shadow_total\":%d,\"lesson_n\":%d,\"id\":%u,\"verdict\":%d,\"reason\":",
        atomic_load(&S->learn.state), atomic_load(&S->learn.step), atomic_load(&S->learn.steps),
        atomic_load(&S->learn.attempt), atomic_load(&S->learn.folds_done), atomic_load(&S->learn.folds),
        atomic_load(&S->learn.cpu_us), atomic_load(&S->learn.wall_ms), atomic_load(&S->learn.shadow_left),
        atomic_load(&S->learn.shadow_total), atomic_load(&S->learn.lesson_n), atomic_load(&S->learn.lesson_id),
        S->learn.report.verdict);
    put_str(b, S->learn.report.reason);
    put(b, ",\"cv\":[");
    for (int c = 0; c < PL_NC; c++) put(b, "%s%.3f", c ? "," : "", S->learn.cv_recall[c]);
    put(b, "],\"audit_old\":[");
    for (int c = 0; c < PL_NC; c++) put(b, "%s%.3f", c ? "," : "", S->learn.report.old_on_memory.recall[c]);
    put(b, "],\"audit_new\":[");
    for (int c = 0; c < PL_NC; c++) put(b, "%s%.3f", c ? "," : "", S->learn.report.cand_on_memory.recall[c]);
    put(b, "]},\"conf\":[");
    for (int t = 0; t < PL_NC; t++) {
        put(b, "%s[", t ? "," : "");
        for (int p = 0; p < PL_NC; p++) put(b, "%s%d", p ? "," : "", S->live_conf_active[t][p]);
        put(b, "]");
    }
    put(b, "],\"recs\":[");
    uint64_t h = atomic_load(&S->rec_head);
    if (*rec_from + PS_NREC < h) *rec_from = h - 60;
    int first = 1;
    for (; *rec_from < h && b->cap - b->n > 4096; (*rec_from)++) {
        const ps_record *r = &S->rec[*rec_from % PS_NREC];
        put(b, "%s{\"seq\":%llu,\"truth\":%u,\"pred\":%u,\"ps\":%d,\"ga\":%llu,\"gs\":%llu,\"rpm\":%.0f,\"us\":%u,"
               "\"p\":[%.3f,%.3f,%.3f,%.3f],\"q\":[%.3f,%.3f,%.3f,%.3f],\"w\":%u}",
            first ? "" : ",", (unsigned long long)r->seq, r->truth, r->pred, r->pred_shadow == 255 ? -1 : r->pred_shadow,
            (unsigned long long)r->gen_active, (unsigned long long)r->gen_shadow, r->rpm, r->infer_us, r->prob[0],
            r->prob[1], r->prob[2], r->prob[3], r->prob_shadow[0], r->prob_shadow[1], r->prob_shadow[2],
            r->prob_shadow[3], r->window_id);
        first = 0;
    }
    put(b, "],\"events\":[");
    uint64_t eh = atomic_load(&S->ev_head);
    if (*ev_from + PS_NEV < eh) *ev_from = eh - PS_NEV;
    first = 1;
    for (; *ev_from < eh && b->cap - b->n > 1024; (*ev_from)++) {
        const ps_event *e = &S->ev[*ev_from % PS_NEV];
        put(b, "%s{\"t\":%.3f,\"k\":%u,\"c\":%u,\"x\":", first ? "" : ",", (e->t_ns - S->boot_ns) / 1e9, e->kind,
            e->code);
        put_str(b, e->text);
        put(b, "}");
        first = 0;
    }
    put(b, "]}\n");
}

/* ------------------------------------------------------------------ TCP */

static void *client(void *arg) {
    int fd = (int)(intptr_t)arg;
    fcntl(fd, F_SETFL, O_NONBLOCK);
    static __thread char out[262144];
    buf b = {out, 0, sizeof out};
    uint64_t rec_from = atomic_load(&S->rec_head) > 60 ? atomic_load(&S->rec_head) - 60 : 0, ev_from = 0;
    char line[512];
    size_t ln = 0;
    for (;;) {
        char in[256];
        ssize_t n = recv(fd, in, sizeof in, 0);
        if (n == 0) break;
        for (ssize_t i = 0; i < n; i++) {
            if (in[i] == '\n' || ln == sizeof line - 1) {
                line[ln] = 0;
                ln = 0;
                char res[256];
                command(line, res, sizeof res);
            } else line[ln++] = in[i];
        }
        b.n = 0;
        state_json(&b, &rec_from, &ev_from);
        size_t off = 0;
        while (off < b.n) {
            ssize_t w = send(fd, out + off, b.n - off, 0);
            if (w < 0) { if (errno == EAGAIN) { usleep(5000); continue; } goto done; }
            off += (size_t)w;
        }
        usleep(100000);
    }
done:
    close(fd);
    return NULL;
}

static void *tcp_server(void *arg) {
    (void)arg;
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PS_TCP_PORT), .sin_addr.s_addr = INADDR_ANY};
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || listen(s, 4) != 0) { perror("ctl: tcp"); return NULL; }
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        pthread_t t;
        pthread_create(&t, NULL, client, (void *)(intptr_t)c);
        pthread_detach(t);
    }
    return NULL;
}

/* ------------------------------------------------------------------ resource manager /dev/plastica */

static resmgr_connect_funcs_t cfuncs;
static resmgr_io_funcs_t iofuncs;
static iofunc_attr_t attr;

static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb) {
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK) return st;
    static char text[4096];
    int a = atomic_load(&S->active_slot), sh = atomic_load(&S->shadow_slot);
    int n = snprintf(text, sizeof text,
                     "plastica: active model gen %llu%s, shadow %s\n"
                     "control 1 kHz: %llu ticks, %llu misses, max lateness %u us\n"
                     "inference: %llu windows, %llu misses, last %u us, max %u us\n"
                     "learner: state %d, step %d/%d, cpu %u us, verdict: %s\n",
                     (unsigned long long)S->slot[a].generation, (S->slot[a].class_mask & 4) ? " (knows ball)" : "",
                     sh >= 0 ? "trialling" : "none", (unsigned long long)atomic_load(&S->t_ctl.count),
                     (unsigned long long)atomic_load(&S->t_ctl.misses), atomic_load(&S->t_ctl.max_late_us),
                     (unsigned long long)atomic_load(&S->t_infer.count), (unsigned long long)atomic_load(&S->t_infer.misses),
                     atomic_load(&S->t_infer.last_us), atomic_load(&S->t_infer.max_us), atomic_load(&S->learn.state),
                     atomic_load(&S->learn.step), atomic_load(&S->learn.steps), atomic_load(&S->learn.cpu_us),
                     S->learn.report.reason[0] ? S->learn.report.reason : "-");
    uint64_t h = atomic_load(&S->ev_head);
    for (uint64_t i = h > 8 ? h - 8 : 0; i < h && n < (int)sizeof text - 200; i++)
        n += snprintf(text + n, sizeof text - (size_t)n, "  %s\n", S->ev[i % PS_NEV].text);
    off_t off = ocb->offset;
    if (off >= n) { MsgReply(ctp->rcvid, 0, NULL, 0); return _RESMGR_NOREPLY; }
    size_t len = (size_t)(n - off);
    if (len > msg->i.nbytes) len = msg->i.nbytes;
    ocb->offset += (off_t)len;
    MsgReply(ctp->rcvid, (long)len, text + off, len);
    return _RESMGR_NOREPLY;
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, iofunc_ocb_t *ocb) {
    int st = iofunc_write_verify(ctp, msg, ocb, NULL);
    if (st != EOK) return st;
    char line[256];
    size_t n = msg->i.nbytes < sizeof line - 1 ? msg->i.nbytes : sizeof line - 1;
    resmgr_msgread(ctp, line, n, sizeof msg->i);
    line[n] = 0;
    char *nl = strchr(line, '\n');
    if (nl) *nl = 0;
    char res[256];
    command(line, res, sizeof res);
    printf("ctl: %s -> %s\n", line, res);
    fflush(stdout);
    _IO_SET_WRITE_NBYTES(ctp, msg->i.nbytes);
    return EOK;
}

int main(void) {
    S = ps_attach(0, 1);
    if (!S) { perror("ctl: shm"); return 1; }
    ps_set_fifo(20);
    pthread_t t;
    pthread_create(&t, NULL, tcp_server, NULL);

    dispatch_t *dpp = dispatch_create();
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cfuncs, _RESMGR_IO_NFUNCS, &iofuncs);
    iofuncs.read = io_read;
    iofuncs.write = io_write;
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);
    resmgr_attr_t ra;
    memset(&ra, 0, sizeof ra);
    ra.nparts_max = 1;
    ra.msg_max_size = 2048;
    if (resmgr_attach(dpp, &ra, "/dev/plastica", _FTYPE_ANY, 0, &cfuncs, &iofuncs, &attr) == -1) {
        perror("ctl: resmgr_attach");
        return 1;
    }
    ps_event_log(S, PS_EV_INFO, 0, "ctl: /dev/plastica ready, telemetry on tcp %d", PS_TCP_PORT);
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if (dispatch_block(ctp) == NULL) continue;
        dispatch_handler(ctp);
    }
}
