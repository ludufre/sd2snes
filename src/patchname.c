#include <string.h>
#include "config.h"
#include "memory.h"
#include "patch.h"

int patch_export_named(char *out, int outlen, const char *patch_path) {
    char nm[EXN_LEN];

    if (sram_readbyte(SRAM_EXPORT_NAME_ADDR) == 'E' && sram_readbyte(SRAM_EXPORT_NAME_ADDR + 1) == 'N') {
        const char *slash = strrchr(patch_path, '/');
        int d = slash ? (int)(slash - patch_path) + 1 : 0, l = 0, i;
        sram_readstrn((uint8_t *)nm, SRAM_EXPORT_NAME_ADDR + EXN_NAME, sizeof(nm));
        nm[sizeof(nm) - 1] = 0;
        for (i = 0; nm[i]; i++) {
            if ((uint8_t)nm[i] < 0x20 || strchr("\\/:*?\"<>|", nm[i])) nm[i] = '_';
            if (nm[i] != ' ' && nm[i] != '.') l = i + 1;
        }
        for (i = 0; i < l && nm[i] == ' '; i++);
        if (i < l) {
            if (d + l - i + 5 > outlen)
                return 0;
            memcpy(out, patch_path, (size_t)d);
            memcpy(out + d, nm + i, (size_t)(l - i));
            memcpy(out + d + l - i, ".sfc", 5);
            return 1;
        }
    }
    return -1;
}

static void exn_put(const char *s, int n, uint32_t at, uint32_t show) {
    char b[EXN_LEN];
    if (n > EXN_LEN - 1) n = 0;
    memcpy(b, s, (size_t)n);
    b[n] = 0;
    sram_writeblock(b, SRAM_EXPORT_NAME_ADDR + at, (uint16_t)(n + 1));
    if (n > EXN_SHOW - 1) memcpy(b + EXN_SHOW - 4, "...", 4);
    sram_writeblock(b, SRAM_EXPORT_NAME_ADDR + show, (uint16_t)(n > EXN_SHOW - 1 ? EXN_SHOW : n + 1));
}

void patch_export_names(const uint8_t *rom_path, const uint8_t *patch_path) {
    const char *p = strrchr((const char *)patch_path, '/'), *r = strrchr((const char *)rom_path, '/');
    const char *pd, *rd;
    int pn, rn, i;
    uint8_t f = EXN_F_NAMES;
    p = p ? p + 1 : (const char *)patch_path;
    r = r ? r + 1 : (const char *)rom_path;
    pd = strrchr(p, '.');
    rd = strrchr(r, '.');
    pn = pd ? (int)(pd - p) : (int)strlen(p);
    rn = rd ? (int)(rd - r) : (int)strlen(r);
    if (pn > EXN_LEN - 1) f |= EXN_F_LONG;
    exn_put(p, pn, EXN_FULL, EXN_FULLD);
    for (i = 0; i < rn && i < pn && (p[i] | 0x20) == (r[i] | 0x20); i++);
    if (rn && i == rn) {
        while (i < pn && strchr(" -_.~", p[i])) i++;
        if (i < pn) f |= EXN_F_SHORT;
        else i = pn;
    } else {
        i = pn;
    }
    exn_put(p + i, pn - i, EXN_SHORT, EXN_SHORTD);
    sram_writebyte(f, SRAM_EXPORT_NAME_ADDR + EXN_FLAGS);
}

