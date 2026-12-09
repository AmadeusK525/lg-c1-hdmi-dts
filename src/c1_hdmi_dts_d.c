/* SPDX-License-Identifier: GPL-2.0-only */
/* c1_hdmi_dts_d -- zero-CPU /dev/kmsg watcher for LG C1 HDMI-input DTS passthrough.
 *
 * Watches /dev/kmsg for HDMI DTS decoder_config + decoder_start_put events,
 * then immediately clears HDMI_IN_0's bypass-path data drop (0x43040008 0 0)
 * and starts + unmutes INCTRL_10 (0x10010000, 0x53030004 0) whenever HDMI ARC
 * or Optical is active in BYPASS (Pass Through) mode.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t running = 1;

static void on_sig(int sig)
{
    (void)sig;
    running = 0;
}

static void log_msg(const char *msg)
{
    FILE *f = fopen("/tmp/c1-hdmi-dts.log", "a");
    if (!f)
        return;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char ts[32];
    strftime(ts, sizeof(ts), "%F %T", &tm);
    fprintf(f, "[%s] %s\n", ts, msg);
    fclose(f);
}

static int read_file_buf(const char *path, char *buf, size_t cap)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, buf, cap - 1);
    close(fd);
    if (n < 0)
        return -1;
    buf[n] = '\0';
    return (int)n;
}

static int write_file_str(const char *path, const char *s)
{
    int fd = open(path, O_WRONLY);
    if (fd < 0)
        return -1;
    size_t len = strlen(s);
    ssize_t n = write(fd, s, len);
    close(fd);
    return (n == (ssize_t)len) ? 0 : -1;
}

static int output_is_bypass(void)
{
    char buf[4096];
    if (read_file_buf("/proc/lgtv-driver/audio/sndout", buf, sizeof(buf)) < 0)
        return 0;
    int in_arc = 0, in_opt = 0;
    int arc_open = 0, arc_conn = 0, arc_byp = 0;
    int opt_open = 0, opt_conn = 0, opt_byp = 0;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        if (line[0] == '[') {
            in_arc = (strcmp(line, "[ARC]") == 0);
            in_opt = (strcmp(line, "[OPTIC]") == 0);
        } else if (in_arc) {
            if (strcmp(line, "Open=1") == 0) arc_open = 1;
            else if (strcmp(line, "Connect=1") == 0) arc_conn = 1;
            else if (strcmp(line, "ArcMode=BYPASS") == 0) arc_byp = 1;
        } else if (in_opt) {
            if (strcmp(line, "Open=1") == 0) opt_open = 1;
            else if (strcmp(line, "Connect=1") == 0) opt_conn = 1;
            else if (strcmp(line, "OpticMode=BYPASS") == 0) opt_byp = 1;
        }
    }
    return (arc_open && arc_conn && arc_byp) || (opt_open && opt_conn && opt_byp);
}

static int find_instance_by_id(const char *prefix, const char *want_id_line, char *out_name, size_t out_cap)
{
    DIR *dir = opendir("/proc/aaudio/instances");
    if (!dir)
        return -1;
    struct dirent *ent;
    char prop_path[320];
    char prop_buf[512];
    int found = 0;
    size_t plen = strlen(prefix);
    while ((ent = readdir(dir)) != NULL) {
        size_t nlen = strlen(ent->d_name);
        if (nlen < plen || nlen >= out_cap || memcmp(ent->d_name, prefix, plen) != 0)
            continue;
        snprintf(prop_path, sizeof(prop_path), "/proc/aaudio/instances/%.64s/prop", ent->d_name);
        if (read_file_buf(prop_path, prop_buf, sizeof(prop_buf)) < 0)
            continue;
        char *save = NULL;
        for (char *line = strtok_r(prop_buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            if (strcmp(line, want_id_line) == 0) {
                memcpy(out_name, ent->d_name, nlen + 1);
                found = 1;
                break;
            }
        }
        if (found)
            break;
    }
    closedir(dir);
    return found ? 0 : -1;
}

static void unmute_dts_bypass(void)
{
    if (!output_is_bypass()) {
        log_msg("skip: ARC/Optical not in BYPASS");
        return;
    }
    usleep(30000);

    char hdmi_name[32] = {0};
    char inctrl_name[32] = {0};
    char cmd_path[128];
    char logbuf[192];

    int got_hdmi = find_instance_by_id("02", "id=(int)16", hdmi_name, sizeof(hdmi_name));
    int got_inctrl = find_instance_by_id("03", "id=(int)91", inctrl_name, sizeof(inctrl_name));

    int r1 = -1, r2 = -1, r3 = -1;
    if (got_hdmi == 0) {
        snprintf(cmd_path, sizeof(cmd_path), "/proc/aaudio/instances/%s/cmd", hdmi_name);
        r1 = write_file_str(cmd_path, "0x43040008 0 0\n");
    }
    if (got_inctrl == 0) {
        snprintf(cmd_path, sizeof(cmd_path), "/proc/aaudio/instances/%s/cmd", inctrl_name);
        r2 = write_file_str(cmd_path, "0x10010000\n");
        r3 = write_file_str(cmd_path, "0x53030004 0\n");
    }
    snprintf(logbuf, sizeof(logbuf),
             "armed DTS bypass: HDMI_IN_0=%s(rc=%d) INCTRL_10=%s(start=%d unmute=%d)",
             got_hdmi == 0 ? hdmi_name : "none", r1,
             got_inctrl == 0 ? inctrl_name : "none", r2, r3);
    log_msg(logbuf);
}

int main(void)
{
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    signal(SIGHUP, on_sig);

    int fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        log_msg("ERROR: cannot open /dev/kmsg");
        return 1;
    }
    lseek(fd, 0, SEEK_END);
    log_msg("c1_hdmi_dts_d started");

    int dts_pending = 0;
    char buf[4096];

    while (running) {
        struct pollfd pfd = {.fd = fd, .events = POLLIN};
        int pr = poll(&pfd, 1, 1000);
        if (pr <= 0)
            continue;

        for (;;) {
            ssize_t n = read(fd, buf, sizeof(buf) - 1);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK)
                    break;
                if (errno == EPIPE)
                    continue;
                usleep(100000);
                break;
            }
            buf[n] = '\0';

            if (strstr(buf, "decoder_config") != NULL && strstr(buf, "hdmi_codec_info") != NULL) {
                dts_pending = (strstr(buf, "LX_HDMI_AUDIO_DTS") != NULL);
            } else if (strstr(buf, "decoder_stop") != NULL) {
                dts_pending = 0;
            } else if (dts_pending && strstr(buf, "decoder_start_put") != NULL) {
                dts_pending = 0;
                unmute_dts_bypass();
            }
        }
    }

    close(fd);
    log_msg("c1_hdmi_dts_d stopped");
    return 0;
}
