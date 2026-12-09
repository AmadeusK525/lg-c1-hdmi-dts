/* SPDX-License-Identifier: GPL-2.0-only */
/* c1_hdmi_dts.ko -- HDMI-input DTS 5.1 passthrough for LG OLED C1 (kernel 4.4.84-229).
 *
 * On LG webOS 6 (C1), the HDMI DSP input (HDMI_IN_0) natively recognizes DTS
 * bitstreams and connects its bypass output port (0x108) directly to the ES
 * renderer (INCTRL_10 -> OUTES_ARC), bypassing the audio decoder completely.
 * However, decoder_hdmi_audiomode_get reports HDMI DTS as codec 48 (0x30),
 * which userspace (libelement-audio-decoder) and kernel (decoder_codec) reject
 * with "Audio is not supported".
 *
 * This module atomically patches the two 'mov w19, #0x30' instructions in
 * decoder_hdmi_audiomode_get to 'mov w19, #0x10' (AC-3), allowing LG's audio
 * stack to build the HDMI_IN_0 -> bypass -> OUTES_ARC graph. Every target
 * instruction word is verified before patching, and all original instructions
 * are atomically restored when enabled=0 or on rmmod.
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long u64;

#define C1_MODULE_SIZE 0x300
#define C1_MODULE_INIT 0x158
#define C1_MODULE_EXIT 0x2d8
#define C1_VERMAGIC "4.4.84 SMP preempt mod_unload aarch64"

extern int printk(const char *fmt, ...);
extern unsigned long kallsyms_lookup_name(const char *name);
extern void get_online_cpus(void);
extern void put_online_cpus(void);
extern int param_set_uint(const char *val, const void *kp);
extern int param_get_uint(char *buf, const void *kp);

struct target_module {
    u8 prefix[24];
    char name[56];
    u8 before_init[C1_MODULE_INIT - 80];
    int (*initialise)(void);
    u8 before_exit[C1_MODULE_EXIT - C1_MODULE_INIT - 8];
    void (*finish)(void);
    u8 suffix[C1_MODULE_SIZE - C1_MODULE_EXIT - 8];
};
_Static_assert(sizeof(struct target_module) == C1_MODULE_SIZE, "module size");
_Static_assert(__builtin_offsetof(struct target_module, initialise) == C1_MODULE_INIT, "init offset");
_Static_assert(__builtin_offsetof(struct target_module, finish) == C1_MODULE_EXIT, "exit offset");

struct target_param_ops {
    u32 flags;
    int (*set)(const char *, const void *);
    int (*get)(char *, const void *);
    void (*free)(void *);
};
struct target_param {
    const char *name;
    struct target_module *mod;
    const void *ops;
    u16 perm;
    signed char level;
    u8 flags;
    void *arg;
};
_Static_assert(sizeof(struct target_param_ops) == 32, "param_ops size");
_Static_assert(sizeof(struct target_param) == 40, "param size");

static u32 *site_dts1;
static u32 *site_dts2;
static u32 *site_mode;
static int (*patch_text_fn)(void **addrs, u32 *insns, int cnt);

static u32 enabled = 1;
static u32 hdmi_mode = 1; /* 0:PCM 1:ES 2:60958ES 3:DTSCD 4:HBR 5:HRA 6:BYTE0 */

#define INSN_MOV_W19_DTS 0x52800613U /* mov w19, #0x30 (48 = DTS) */
#define INSN_MOV_W19_AC3 0x52800213U /* mov w19, #0x10 (16 = AC3) */
#define INSN_MOV_W0_1    0x52800020U /* mov w0, #1 (HDMI_IN_0 mode = ES) */

static int apply_state(void)
{
    void *addrs[3];
    u32 insns[3];
    int rc;

    if (!site_dts1 || !site_dts2 || !site_mode || !patch_text_fn)
        return -19;

    addrs[0] = site_dts1;
    addrs[1] = site_dts2;
    addrs[2] = site_mode;

    if (enabled) {
        u32 m = hdmi_mode <= 7U ? hdmi_mode : 1U;
        insns[0] = INSN_MOV_W19_AC3;
        insns[1] = INSN_MOV_W19_AC3;
        insns[2] = 0x52800000U | (m << 5);
    } else {
        insns[0] = INSN_MOV_W19_DTS;
        insns[1] = INSN_MOV_W19_DTS;
        insns[2] = INSN_MOV_W0_1;
    }

    get_online_cpus();
    rc = patch_text_fn(addrs, insns, 3);
    put_online_cpus();
    printk("c1_hdmi_dts: apply enabled=%u hdmi_mode=%u rc=%d\n", enabled, hdmi_mode, rc);
    return rc;
}

static int param_set_apply(const char *val, const void *kp)
{
    int rc = param_set_uint(val, kp);
    if (rc == 0)
        rc = apply_state();
    return rc;
}

static int c1_hdmi_dts_init(void)
{
    u64 fn_hdmi = kallsyms_lookup_name("decoder_hdmi_audiomode_get");
    u64 fn_input = kallsyms_lookup_name("_AUDIO_SetDecoderParam_Input");
    u64 fn_patch = kallsyms_lookup_name("aarch64_insn_patch_text");

    if (!fn_hdmi || !fn_input || !fn_patch) {
        printk("c1_hdmi_dts: missing symbol(s) hdmi=%lx input=%lx patch=%lx\n", fn_hdmi, fn_input, fn_patch);
        return -19;
    }

    site_dts1 = (u32 *)(fn_hdmi + 0x380UL);
    site_dts2 = (u32 *)(fn_hdmi + 0x3e8UL);
    site_mode = (u32 *)(fn_input + 0x2e4UL);
    patch_text_fn = (int (*)(void **, u32 *, int))fn_patch;

    if (*site_dts1 != INSN_MOV_W19_DTS || *site_dts2 != INSN_MOV_W19_DTS || *site_mode != INSN_MOV_W0_1) {
        printk("c1_hdmi_dts: refused (unexpected insns: dts1=%08x dts2=%08x mode=%08x)\n",
               *site_dts1, *site_dts2, *site_mode);
        site_dts1 = site_dts2 = site_mode = (u32 *)0;
        return -19;
    }

    return apply_state();
}

static void c1_hdmi_dts_exit(void)
{
    enabled = 0;
    apply_state();
    printk("c1_hdmi_dts: unloaded, stock instructions restored\n");
}

struct target_module __this_module
    __attribute__((section(".gnu.linkonce.this_module"), aligned(64), used)) = {
        .name = "c1_hdmi_dts",
        .initialise = c1_hdmi_dts_init,
        .finish = c1_hdmi_dts_exit,
};

static const struct target_param_ops apply_ops = {0, param_set_apply, param_get_uint, (void *)0};

static const struct target_param parameters[]
    __attribute__((section("__param"), aligned(8), used)) = {
        {"enabled", &__this_module, &apply_ops, 0644, -1, 0, &enabled},
        {"hdmi_mode", &__this_module, &apply_ops, 0644, -1, 0, &hdmi_mode},
};

static const char mod_license[] __attribute__((section(".modinfo"), used)) = "license=GPL";
static const char mod_vermagic[] __attribute__((section(".modinfo"), used)) = "vermagic=" C1_VERMAGIC;
static const char mod_desc[] __attribute__((section(".modinfo"), used)) =
    "description=LG C1 (4.4.84) HDMI-input DTS passthrough";

__asm__(
    ".pushsection .plt,\"ax\",%progbits\n.byte 0\n.popsection\n"
    ".pushsection .init.plt,\"a\",%progbits\n.byte 0\n.popsection\n");
