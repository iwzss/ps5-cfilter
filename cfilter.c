/* Color Filter Standalone: applies the VI-Patch / Leonida Enhanced Edition Color filter presets to GTA VI
 * (PPSA38500 v01.002.001) as a separate payload, without needing the "Unlock hidden settings" rows (which collide
 * with LPZ-Framegen's blob) and without touching the LEE/VI-Patch ELF. It writes the game's color override slot
 * and, so the game's 1.0 flash / off between ticks in cutscenes never shows (LEE #206), puts a 108 B hook cave in
 * the free tail of .text (no own memory block). The filter logic (colorfilter.h) is from Leonida Enhanced Edition
 * 1.1.0 / VI-Patch (SoftCastleCode and contributors, GPL-3.0); the process/page-table helpers are the same ones the
 * payloads use.
 *
 * Config: /data/cfilter/colorfilter.txt (same format as LEE's file: preset=<n>, strength=<0..10>); if missing, it
 * falls back to /data/leonida-ee/colorfilter.txt then /data/vi-patch/colorfilter.txt. Read again every second.
 * If the Unlock hidden settings rows are present (LEE/VI-Patch with the rows in place), this payload stands down
 * and leaves the slot to that payload.
 * Log: /data/cfilter/payload.log */
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/user.h>
#include <ps5/kernel.h>
#include <ps5/klog.h>
#include "colorfilter.h"

#define VERSION   "1.1.0"
#define DIR_      "/data/cfilter"
#define CFG1      DIR_ "/colorfilter.txt"
#define CFG2      "/data/leonida-ee/colorfilter.txt"
#define CFG3      "/data/vi-patch/colorfilter.txt"
#define TITLE     "PPSA38500"
#define LOCK_PORT 47993

/* Row title words of the hidden settings rows (present only when Unlock hidden settings is applied). */
#define CFROW_TITLE_0 0x9EC9960u
#define CFROW_TITLE_1 0x9EC99B0u

static FILE *g_log;
static int local_tm(time_t t, struct tm *tm) {
    memset(tm, 0, sizeof *tm);
    (void)localtime_r(&t, tm);
    return tm->tm_mday >= 1 && tm->tm_mday <= 31 && tm->tm_mon >= 0 && tm->tm_mon <= 11;
}
static void lg(const char *fmt, ...) {
    char b[1024]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (g_log) {
        struct timeval tv; struct tm tm; char ts[32] = "";
        gettimeofday(&tv, NULL);
        if (local_tm(tv.tv_sec, &tm)) strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tm);
        fprintf(g_log, "%s.%03d %s\n", ts, (int)(tv.tv_usec / 1000), b); fflush(g_log);
    }
    klog_printf("[cfilter] %s\n", b);
}
static int64_t now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ------------------------------------------------ game process (from Leonida Enhanced Edition) */
int sceKernelGetAppInfo(pid_t pid, void *info);
static int title_of(pid_t pid, char out[16]) {
    uint8_t info[0x100]; size_t i, k;
    memset(info, 0, sizeof info);
    if (sceKernelGetAppInfo(pid, info)) return -1;
    for (i = 0; i + 9 <= sizeof info; i++) {
        for (k = 0; k < 9; k++) {
            uint8_t c = info[i + k];
            if (k < 4 ? (c < 'A' || c > 'Z') : (c < '0' || c > '9')) break;
        }
        if (k == 9) { memcpy(out, info + i, 9); out[9] = 0; return 0; }
    }
    return -1;
}
static pid_t find_gta(void) {
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
    size_t sz = 0; uint8_t *buf, *p; pid_t found = -1; char tid[16];
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) || !(buf = malloc(sz))) return -1;
    if (sysctl(mib, 4, buf, &sz, NULL, 0)) { free(buf); return -1; }
    for (p = buf; p < buf + sz;) {
        struct kinfo_proc *ki = (struct kinfo_proc *)p;
        if (ki->ki_structsize <= 0) break;
        p += ki->ki_structsize;
        if (ki->ki_pid <= 0 || strncmp(ki->ki_comm, "eboot.bin", 9)) continue;
        if (!title_of(ki->ki_pid, tid) && !strcmp(tid, TITLE)) { found = ki->ki_pid; break; }
    }
    free(buf);
    return found;
}
static uint64_t eboot_base(pid_t pid) {
    uint32_t h;
    if (kernel_dynlib_handle(pid, "eboot.bin", &h)) return 0;
    intptr_t b = kernel_dynlib_mapbase_addr(pid, h);
    return b > 0 ? (uint64_t)b : 0;
}

/* ------------------------------------------------ physical memory access (page walk + direct map) */
static uint64_t g_dmap, g_cr3, g_base;
static uint64_t proc_cr3(pid_t pid) {
    intptr_t proc = kernel_get_proc(pid);
    if (!proc || !KERNEL_OFFSET_VMSPACE_VM_PMAP) return 0;
    uint64_t vms = (uint64_t)kernel_getlong(proc + KERNEL_OFFSET_PROC_P_VMSPACE);
    uint64_t d[2];
    if (!vms || kernel_copyout((intptr_t)(vms + KERNEL_OFFSET_VMSPACE_VM_PMAP + 32), d, sizeof d)) return 0;
    g_dmap = d[0] - d[1];
    return d[1];
}
static uint64_t v2p(uint64_t va, uint64_t *lim) {
    uint64_t e = g_cr3 & 0x000ffffffffff000ull;
    for (int sh = 39; sh >= 12; sh -= 9) {
        e = (uint64_t)kernel_getlong((intptr_t)(g_dmap + e + ((va >> sh) & 0x1ff) * 8));
        if (!(e & 1)) return (uint64_t)-1;
        if ((e & 0x80) || sh == 12) {
            e &= (1ull << 52) - (1ull << sh);
            e |= va & ((1ull << sh) - 1);
            if (lim) *lim = (e | ((1ull << sh) - 1)) + 1;
            return e;
        }
        e &= 0x000ffffffffff000ull;
    }
    return (uint64_t)-1;
}
static int phys_rw(uint64_t va, void *buf, size_t len, int wr) {
    uint8_t *p = buf;
    while (len) {
        uint64_t lim = 0, pa = v2p(va, &lim);
        if (pa == (uint64_t)-1) return -1;
        size_t c = (size_t)(lim - pa); if (c > len) c = len;
        if (!c || lim <= pa) return -1;
        int r = wr ? kernel_copyin(p, (intptr_t)(g_dmap + pa), c) : kernel_copyout((intptr_t)(g_dmap + pa), p, c);
        if (r) return -1;
        va += c; p += c; len -= c;
    }
    return 0;
}
static int cf_prd(void *c, uint64_t va, void *b, size_t n) { (void)c; return phys_rw(va, b, n, 0); }
static int cf_pwr(void *c, uint64_t va, const void *b, size_t n) { (void)c; return phys_rw(va, (void *)b, n, 1); }
static uint32_t joaat_l(const char *s) {
    uint32_t h = 0; for (; *s; s++) { h += (uint8_t)*s; h += h << 10; h ^= h >> 6; } h += h << 3; h ^= h >> 11; return h + (h << 15);
}
static int row_here(uint32_t rva, uint32_t key) { uint32_t w = 0; return !phys_rw(g_base + rva, &w, 4, 0) && w == key; }

/* Color filter presets (from Leonida Enhanced Edition 1.1.0 vipatch.c / VI-Patch PR #105): row value = index, 0 = Off.
   hash = joaat of the game's timecycle modifier name; CF_VARS presets use the {var, value, value B} lists on the host. */
#define CF_NV(a) (uint8_t)(sizeof a / sizeof a[0])
static const struct cf_prm CF_V_MEXICO[] = { {679, 1.0f, 0}, {680, 0.6f, 0}, {681, 0.2f, 0}, {654, 0.8f, 0} };
static const struct cf_prm CF_V_BLEACH[] = { {984, 1.0f, 1.0f}, {1003, 0.4f, 0}, {1007, 1.4f, 0} };
static const struct cf_prm CF_V_COLD[] = { {679, 0.5f, 0}, {680, 0.75f, 0}, {681, 1.0f, 0}, {654, 0.8f, 0} };
static const struct cf_prm CF_V_MATRIX[] = { {679, 0.6f, 0}, {680, 1.0f, 0}, {681, 0.6f, 0}, {984, 1.0f, 1.0f}, {1007, 1.2f, 0} };
static const struct cf_preset CF_PRESETS[] = {
  { "Off", CF_GAME, 0, 0, NULL, 0 },
  { "Vice Neon", CF_GAME, 0x31ff0742u, 10, NULL, 0 },
  { "Miami Pink", CF_GAME, 0x1ed22753u, 8, NULL, 0 },
  { "Mexico Filter", CF_VARS, 0, 10, CF_V_MEXICO, CF_NV(CF_V_MEXICO) },
  { "Golden Hour", CF_GAME, 0xbe2a1262u, 10, NULL, 0 },
  { "Synthwave", CF_GAME, 0x4c573bf2u, 10, NULL, 0 },
  { "Noir", CF_GAME, 0x4d59e4ecu, 10, NULL, 0 },
  { "Old Film", CF_GAME, 0x01057e68u, 10, NULL, 0 },
  { "Night Vision", CF_GAME, 0xcbb5568au, 10, NULL, 0 },
  { "Bleach", CF_VARS, 0, 10, CF_V_BLEACH, CF_NV(CF_V_BLEACH) },
  { "Cold Blue", CF_VARS, 0, 10, CF_V_COLD, CF_NV(CF_V_COLD) },
  { "Matrix", CF_VARS, 0, 10, CF_V_MATRIX, CF_NV(CF_V_MATRIX) },
};
#define CF_N (int)(sizeof CF_PRESETS / sizeof CF_PRESETS[0])

/* ------------------------------------------------ Color filter state */
static struct cf_state g_cf;
static int32_t g_cf_idx[CF_N];
static int g_cf_ready, g_cf_n_last, g_cf_tries, g_cf_err, g_standdown;
static int64_t g_cf_try;
static int32_t g_cf_host; static uint64_t g_cf_hobj; static int g_cf_loaded;
static uint32_t g_preset, g_strength; static int g_cfg_have, g_cfg_logged;

/* Anti-flash hook (from Leonida Enhanced Edition 1.1.0 #206, asm/cf_apply_own.asm): the game's per-frame override
   slot check applies our preset at CF_OWN_STR while the slot is off or holds our index, so the game turning the
   slot on at 1.0 or off at scene changes (0x4D906F2 / 0x4D903E0 / 0x4D90440) cannot flash the filter between two
   ticks. Cave: 108 B in the free tail of .text (LEE cave map gap 0x8F69580..0x8F6A220); CF_OWN_IDX / CF_OWN_STR
   live in the free bss gap 0xE7C7F08..0xE7C7F20, NOT in the cave page: the game's .text is execute-only memory
   (XO), a data read there killed the game with SYSTEM_XO_VIOLATION. Site 0xA72810 (cmp byte [CF_OV_ON],1; je
   0xA73026) gets a jmp to the cave; the original 13 bytes go back if the Unlock hidden settings rows appear (LEE
   takes the filter over and installs its own hook at the same site). Without the hook the filter still works. */
#define CF_HOOK_SITE  0xA72810u
#define CF_HOOK_RVA   0x8F69580u
#define CF_HOOK_SZ    108u
#define CF_OWN_IDX    0xE7C7F10u
#define CF_OWN_STR    0xE7C7F14u
/* LEE 1.1.0 asm/cf_apply_own.asm relocated to CF_HOOK_RVA, state moved from the cave page to bss */
static const uint8_t CF_HOOK_CAVE[CF_HOOK_SZ] = {
    0x8b, 0x05, 0x8a, 0xe9, 0x85, 0x05, 0x85, 0xc0, 0x78, 0x50, 0x80, 0x3d,
    0x1b, 0x30, 0x83, 0x04, 0x01, 0x75, 0x08, 0x3b, 0x05, 0x0b, 0x30, 0x83,
    0x04, 0x75, 0x3f, 0x0f, 0xb7, 0x0d, 0xd6, 0xdb, 0x82, 0x04, 0x39, 0xc8,
    0x73, 0x22, 0x48, 0x8b, 0x0d, 0xc3, 0xdb, 0x82, 0x04, 0x48, 0x8b, 0x3c,
    0xc1, 0x48, 0x85, 0xff, 0x74, 0x12, 0xc5, 0xfa, 0x10, 0x05, 0x56, 0xe9,
    0x85, 0x05, 0xbe, 0xff, 0xff, 0xff, 0xff, 0xe8, 0x08, 0x64, 0xa1, 0xfa,
    0x80, 0x3d, 0xdd, 0x2f, 0x83, 0x04, 0x01, 0x0f, 0x84, 0x7f, 0x9a, 0xb0,
    0xf7, 0xe9, 0x43, 0x92, 0xb0, 0xf7, 0x80, 0x3d, 0xcb, 0x2f, 0x83, 0x04,
    0x01, 0x0f, 0x84, 0x3f, 0x9a, 0xb0, 0xf7, 0xe9, 0x31, 0x92, 0xb0, 0xf7,
};
static const uint8_t CF_HOOK_ORIG[13] = {
    0x80, 0x3d, 0x95, 0x9d, 0xd2, 0x0c, 0x01, 0x0f, 0x84, 0x09, 0x08, 0x00, 0x00,
};
static const uint8_t CF_HOOK_NEW[13] = {          /* jmp CF_HOOK_RVA + 8 nops */
    0xe9, 0x6b, 0x6d, 0x4f, 0x08, 0x0f, 0x1f, 0x44, 0x00, 0x00, 0x0f, 0x1f, 0x00,
};
static int g_cf_hook;                             /* 0 not yet, 1 in, -1 site/cave not ours */
static int32_t g_cf_oidx; static float g_cf_ostr;
static void cf_own_set(int32_t idx, float s) {    /* strength first, then the index */
    if (phys_rw(g_base + CF_OWN_STR, &s, 4, 1) || phys_rw(g_base + CF_OWN_IDX, &idx, 4, 1)) return;
    g_cf_oidx = idx; g_cf_ostr = s;
}
/* 0 = hook put in now, 1 = hook left by an earlier run of this payload, -1 = site or cave not ours to use */
static int cf_own_install(int32_t idx, float s) {
    uint8_t site[13], blk[CF_HOOK_SZ];
    if (phys_rw(g_base + CF_HOOK_SITE, site, 13, 0) || phys_rw(g_base + CF_HOOK_RVA, blk, sizeof blk, 0)) return -1;
    int site_orig = !memcmp(site, CF_HOOK_ORIG, 13), site_ours = !memcmp(site, CF_HOOK_NEW, 13);
    int cave_ours = !memcmp(blk, CF_HOOK_CAVE, CF_HOOK_SZ), blk_free = 1;
    for (size_t i = 0; i < sizeof blk; i++) if (blk[i]) { blk_free = 0; break; }
    if (!site_orig && !site_ours) return -1;                    /* another payload hooked the site */
    if (!site_ours) {
        if (!blk_free && !cave_ours) return -1;                 /* cave area taken */
        if (phys_rw(g_base + CF_HOOK_RVA, (void *)CF_HOOK_CAVE, CF_HOOK_SZ, 1)) return -1;
        if (phys_rw(g_base + CF_OWN_STR, &s, 4, 1) || phys_rw(g_base + CF_OWN_IDX, &idx, 4, 1)) return -1;
        if (phys_rw(g_base + CF_HOOK_SITE, (void *)CF_HOOK_NEW, 13, 1)) return -1;
        if (phys_rw(g_base + CF_HOOK_SITE, site, 13, 0) || memcmp(site, CF_HOOK_NEW, 13)) return -1;
    } else {
        if (!cave_ours) return -1;
        if (phys_rw(g_base + CF_OWN_STR, &s, 4, 1) || phys_rw(g_base + CF_OWN_IDX, &idx, 4, 1)) return -1;
    }
    g_cf_oidx = idx; g_cf_ostr = s;
    return site_ours;
}
static void cf_own_sync(int32_t idx, float s) {             /* idx < 0 = not applying */
    if (g_cf_hook < 0) return;
    if (!g_cf_hook) {
        if (idx < 0) return;                                /* off: nothing to hook yet */
        int r = cf_own_install(idx, s);
        if (r < 0) {
            g_cf_hook = -1;
            lg("Color filter: apply hook FAILED (site %x or cave %x not as expected): slot only, as before", CF_HOOK_SITE, CF_HOOK_RVA);
            return;
        }
        g_cf_hook = 1;
        lg("Color filter: apply hook %s", r ? "already in" : "in");
        return;
    }
    if (idx != g_cf_oidx || s != g_cf_ostr) cf_own_set(idx, s);
}
static void cf_own_remove(void) {                           /* Unlock hidden settings rows came up: give LEE the site */
    if (g_cf_hook <= 0) return;
    uint8_t site[13]; int32_t idx = -1; float s = 0.0f;
    phys_rw(g_base + CF_OWN_STR, &s, 4, 1);
    phys_rw(g_base + CF_OWN_IDX, &idx, 4, 1);
    if (!phys_rw(g_base + CF_HOOK_SITE, site, 13, 0) && !memcmp(site, CF_HOOK_NEW, 13) &&
        !phys_rw(g_base + CF_HOOK_SITE, (void *)CF_HOOK_ORIG, 13, 1))
        lg("Color filter: apply hook removed");
    else
        lg("Color filter: apply hook not removed (site %x changed or write failed)", CF_HOOK_SITE);
    g_cf_hook = 0; g_cf_oidx = -1; g_cf_ostr = 0.0f;
}

static void cf_reset(void) {
    g_cf = (struct cf_state){ CF_OFF, -1, -1 };
    g_cf_ready = 0; g_cf_n_last = -1; g_cf_tries = 0; g_cf_err = 0; g_cf_try = 0;
    g_cf_host = -1; g_cf_hobj = 0; g_cf_loaded = -1;
    g_standdown = 0;
    g_cf_hook = 0; g_cf_oidx = -1; g_cf_ostr = 0.0f;
    for (int i = 0; i < CF_N; i++) g_cf_idx[i] = -1;
}
static int cfg_read(uint32_t *p, uint32_t *s) {
    const char *paths[3] = { CFG1, CFG2, CFG3 };
    char b[512]; size_t n = 0; FILE *f = NULL;
    for (int i = 0; i < 3 && !f; i++) f = fopen(paths[i], "r");
    if (!f) return -1;
    n = fread(b, 1, sizeof b - 1, f); fclose(f);
    b[n] = 0;
    uint32_t pp, ss;
    if (cf_cfg_parse(b, &pp, &ss)) return -1;
    if (pp >= (uint32_t)CF_N) pp = 0;
    if (ss > 10) ss = 10;
    *p = pp; *s = ss;
    return 0;
}
static void cf_tick(int64_t now) {
    struct cf_mem m = { cf_prd, cf_pwr, NULL, g_base };
    int rows = row_here(CFROW_TITLE_0, joaat_l("vip_color_filter")) && row_here(CFROW_TITLE_1, joaat_l("vip_filter_strength"));
    if (rows) {
        if (!g_standdown) {
            lg("Unlock hidden settings rows are present: another payload (Leonida Enhanced/VI-Patch) manages the Color filter; standing down");
            g_standdown = 1;
        }
        cf_step(&m, &g_cf, -1, 0.0f);       /* clears only a slot we wrote ourselves */
        cf_own_remove();                    /* and gives the hook site back to LEE */
        return;
    }
    if (g_standdown) { lg("Color filter rows gone: standalone takes over"); cf_reset(); }
    if (now >= g_cf_try) {
        g_cf_try = now + 1000;
        int n = cf_mods_count(&m);
        if (!g_cf_ready) {
            g_cf_tries++;
            if (n <= 0 || n != g_cf_n_last) {
                g_cf_n_last = n;
                if (g_cf_tries == 60) lg("Color filter: modifier table not ready after 60 s");
                return;
            }
            if (cf_host_find(&m, &g_cf_host, &g_cf_hobj)) g_cf_host = -1;
            g_cf_loaded = -1;
            int ok = cf_resolve(&m, CF_PRESETS, CF_N, g_cf_idx, g_cf_host);
            if (ok < CF_N - 1 && g_cf_tries < 30) return;       /* table may still be filling: try again */
            lg("Color filter: %d modifiers, %d of %d presets found, host modifier %d", n, ok, CF_N - 1, g_cf_host);
            for (int i = 1; i < CF_N; i++) if (g_cf_idx[i] < 0) lg("  preset '%s' not available", CF_PRESETS[i].name);
            if (cf_adopt(&m, &g_cf, g_cf_idx, CF_N)) lg("Color filter: took back the filter left in the slot (modifier %d)", g_cf.idx);
            g_cf_ready = 1;
        } else if (n > 0 && n != g_cf_n_last) {             /* table rebuilt (e.g. a load): indices may have moved */
            g_cf_n_last = n;
            if (cf_host_find(&m, &g_cf_host, &g_cf_hobj)) g_cf_host = -1;
            g_cf_loaded = -1;
            int ok = cf_resolve(&m, CF_PRESETS, CF_N, g_cf_idx, g_cf_host);
            lg("Color filter: modifier table changed (%d), %d of %d presets found", n, ok, CF_N - 1);
        }
    }
    if (!g_cf_ready) return;
    uint32_t p = g_cfg_have ? g_preset : 0, s = g_strength;
    if (p && CF_PRESETS[p].kind == CF_VARS && g_cf_idx[p] >= 0 && g_cf_loaded != (int)p) {
        if (cf_host_set(&m, g_cf_hobj, CF_PRESETS[p].vars, CF_PRESETS[p].nvars)) { lg("Color filter: host not writable"); return; }
        g_cf_loaded = (int)p;
    }
    float want_s = (float)cf_strength(CF_PRESETS, CF_N, p, s) / 10.0f;
    int32_t idx = p ? g_cf_idx[p] : -1;
    int ev = cf_step(&m, &g_cf, idx, want_s);
    cf_own_sync(g_cf.mode == CF_APPLYING ? g_cf.idx : -1, want_s);
    if (ev == CF_EV_YIELD) lg("Color filter: the game uses the slot (modifier %d), stepping aside", g_cf.game_idx);
    else if (ev == CF_EV_RESUME) lg("Color filter: slot free again, filter back on");
    else if (ev == CF_EV_ERR) { if (!g_cf_err) lg("Color filter: override slot not readable / writable"); g_cf_err = 1; }
    else g_cf_err = 0;
}

int main(void) {
    struct sockaddr_in sa; int lock = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&sa, 0, sizeof sa); sa.sin_family = AF_INET; sa.sin_port = htons(LOCK_PORT);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (lock < 0 || bind(lock, (struct sockaddr *)&sa, sizeof sa)) return 1;   /* another copy is running */
    syscall(SYS_thr_set_name, -1, "cfilter.elf");
    mkdir(DIR_, 0777);
    rename(DIR_ "/payload.log", DIR_ "/payload.log.1");
    g_log = fopen(DIR_ "/payload.log", "w");
    lg("Color Filter Standalone v" VERSION " fw %08x (GTA VI " TITLE " 01.002.001)", kernel_get_fw_version());
    pid_t pid = -1;
    int64_t next_find = 0, next_alive = 0, next_cfg = 0;
    cf_reset();
    for (;;) {
        int64_t now = now_ms();
        if (now >= next_cfg) {
            next_cfg = now + 1000;
            uint32_t p = 0, s = 0;
            if (cfg_read(&p, &s)) {
                if (g_cfg_have || !g_cfg_logged) { lg("no colorfilter.txt found: filter off"); g_cfg_logged = 1; }
                g_cfg_have = 0;
            } else {
                g_cfg_have = 1;
                if (!g_cfg_logged || p != g_preset || s != g_strength) {
                    g_cfg_logged = 1;
                    lg("Color filter: preset %u (%s) strength %u", p, CF_PRESETS[p].name, s);
                }
            }
            g_preset = p; g_strength = s;
        }
        if (pid <= 0) {
            if (now >= next_find) {
                next_find = now + 400;
                pid_t p = find_gta();
                if (p > 0) {
                    uint64_t base = 0, cr3 = 0;
                    for (int i = 0; i < 400 && !(base = eboot_base(p)); i++) usleep(5000);
                    for (int i = 0; i < 200 && !(cr3 = proc_cr3(p)); i++) usleep(10000);
                    if (base && cr3) {
                        pid = p; g_base = base; g_cr3 = cr3;
                        cf_reset();
                        lg("GTA VI attached: pid %d base 0x%llx cr3 %llx", (int)pid, (unsigned long long)base, (unsigned long long)cr3);
                    } else {
                        lg("GTA VI pid %d found but eboot base/page tables not readable yet: retrying", (int)p);
                    }
                }
            }
            usleep(50000);
            continue;
        }
        if (now >= next_alive) {
            next_alive = now + 1000;
            if (proc_cr3(pid) != g_cr3) { lg("GTA VI closed: waiting for the next launch"); pid = -1; cf_reset(); continue; }
        }
        cf_tick(now);
        usleep(100000);
    }
}
