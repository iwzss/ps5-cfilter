#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>
#include <ps5/kernel.h>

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
        if (!title_of(ki->ki_pid, tid) && !strcmp(tid, "PPSA38500")) { found = ki->ki_pid; break; }
    }
    free(buf);
    return found;
}
int main(void) {
    FILE *f = fopen("/data/cfilter/peek.txt", "w");
    if (!f) return 1;
    pid_t pid = find_gta();
    fprintf(f, "pid=%d\n", (int)pid);
    if (pid > 0) {
        uint8_t b[32] = {0};
        int rc = kernel_proc_copyout(pid, 0x400000ull + 0x852213b, b, 16);
        fprintf(f, "hook rc=%d bytes=", rc);
        for (int i = 0; i < 5; i++) fprintf(f, "%02x", b[i]);
        fprintf(f, "\n");
        uint8_t ov[16] = {0};
        rc = kernel_proc_copyout(pid, 0x400000ull + 0xD79C5A4, ov, 16);
        int32_t idx = 0; float str = 0; uint8_t on = 0;
        memcpy(&idx, ov, 4); memcpy(&str, ov + 4, 4); memcpy(&on, ov + 8, 1);
        fprintf(f, "ov rc=%d idx=%d str=%.2f on=%u\n", rc, idx, (double)str, on);
        /* cfilter anti-flash hook: site 0xA72810 (orig 803d959dd20c010f8409080000), cave 0x8F69580 (108 B),
           CF_OWN_IDX 0xE7C7F10, CF_OWN_STR 0xE7C7F14 (bss, not in the XO .text page) */
        memset(b, 0, sizeof b);
        rc = kernel_proc_copyout(pid, 0x400000ull + 0xA72810, b, 16);
        fprintf(f, "cf_site rc=%d bytes=", rc);
        for (int i = 0; i < 13; i++) fprintf(f, "%02x", b[i]);
        fprintf(f, "\n");
        static uint8_t cave[0x100];
        memset(cave, 0, sizeof cave);
        rc = kernel_proc_copyout(pid, 0x400000ull + 0x8F69580, cave, sizeof cave);
        int nz = 0;
        for (int i = 0; i < (int)sizeof cave; i++) if (cave[i]) nz++;
        fprintf(f, "cf_cave rc=%d nonzero=%d first=", rc, nz);
        for (int i = 0; i < 8; i++) fprintf(f, "%02x", cave[i]);
        fprintf(f, "\n");
        int32_t oidx = -1; float ostr = 0;
        int r1 = kernel_proc_copyout(pid, 0x400000ull + 0xE7C7F10, &oidx, 4);
        int r2 = kernel_proc_copyout(pid, 0x400000ull + 0xE7C7F14, &ostr, 4);
        fprintf(f, "cf_own rc=%d/%d idx=%d str=%.2f\n", r1, r2, oidx, (double)ostr);
    }
    fclose(f);
    return 0;
}
