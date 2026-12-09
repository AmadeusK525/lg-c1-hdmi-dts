/* SPDX-License-Identifier: GPL-2.0-only */
/* hpd64 -- 64-bit V4L2 RestartHPD ioctl caller for LG webOS 6 (/dev/video12).
 *
 * Writing a new EDID to /proc/lg/hdmi20/port<N>/edid_file_rw does not trigger
 * HDMI hot-plug detect by itself. This calls VIDIOC_S_EXT_CTRLS (ctrl 0x985909,
 * action 2 = RestartHPD) with a 64-bit pointer layout so connected HDMI sources
 * re-read the updated EDID without unplugging the cable.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define CTRL_ID           0x985909u
#define CTRL_CLASS        0x00980000u
#define IOCTL_S_EXT_CTRLS 0xC0205648u

static uint8_t payload[16];
static uint8_t elem[32];
static uint8_t outer[64];

static int run_ioctl(int fd, int layout, int port, int action)
{
    memset(payload, 0, sizeof(payload));
    memset(elem, 0, sizeof(elem));
    memset(outer, 0, sizeof(outer));

    *(uint32_t *)(payload + 0) = (uint32_t)port;
    *(uint32_t *)(payload + 4) = (uint32_t)action;

    *(uint32_t *)(elem + 0) = CTRL_ID;
    *(uint32_t *)(elem + 4) = 8;
    *(uint32_t *)(elem + 8) = 0;

    uint64_t pa = (uint64_t)(uintptr_t)payload;
    if (layout == 0) {
        memcpy(elem + 12, &pa, 8);
    } else {
        uint32_t p32 = (uint32_t)(uintptr_t)payload;
        memcpy(elem + 8, &p32, 4);
        memcpy(elem + 12, &p32, 4);
    }

    *(uint32_t *)(outer + 0) = CTRL_CLASS;
    *(uint32_t *)(outer + 4) = 1;
    *(uint32_t *)(outer + 8) = 0;
    uint64_t ea = (uint64_t)(uintptr_t)elem;
    memcpy(outer + 24, &ea, 8);

    errno = 0;
    return ioctl(fd, IOCTL_S_EXT_CTRLS, outer);
}

int main(int argc, char **argv)
{
    int port = argc > 1 ? atoi(argv[1]) : 4;
    int action = argc > 2 ? atoi(argv[2]) : 2;
    if (port < 1 || port > 4) {
        fprintf(stderr, "usage: %s <port 1..4> [action=2]\n", argv[0]);
        return 2;
    }

    int fd = open("/dev/video12", O_RDWR);
    if (fd < 0) {
        perror("open /dev/video12");
        return 2;
    }

    int r = run_ioctl(fd, 0, port, action);
    if (r < 0 && errno == EFAULT)
        r = run_ioctl(fd, 1, port, action);
    close(fd);
    return r == 0 ? 0 : 1;
}
