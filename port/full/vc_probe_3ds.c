/* Read-only inspection of the user's installed English Silver VC archive.
 * This utility never opens archive files with FS_OPEN_WRITE or commits it. */
#include <3ds.h>
#include "ps2_vc.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define ROOT "sdmc:/3ds/PokemonStadium2/vc-silver-inspect"
#define TITLE UINT64_C(0x0004000000172700)
static FILE *log_file;
static void report(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt); vprintf(fmt, args); va_end(args);
    if (log_file) {
        va_start(args, fmt); vfprintf(log_file, fmt, args); va_end(args);
        fflush(log_file);
    }
}
static bool directory(const char *path) {
    if (!mkdir(path, 0777)) return true;
    struct stat st;
    return errno == EEXIST && !stat(path, &st) && S_ISDIR(st.st_mode);
}
static bool export_file(const char *path, const uint8_t *data, size_t size) {
    FILE *file = fopen(path, "wb"); if (!file) return false;
    bool ok = fwrite(data, 1, size, file) == size;
    if (fflush(file)) ok = false;
    if (fclose(file)) ok = false;
    if (!ok) return false;
    file = fopen(path, "rb"); if (!file) return false;
    uint8_t block[1024]; size_t offset = 0;
    while (offset < size && ok) {
        size_t n = size-offset < sizeof block ? size-offset : sizeof block;
        ok = fread(block, 1, n, file) == n && !memcmp(block, data+offset, n);
        offset += n;
    }
    if (fgetc(file) != EOF || ferror(file)) ok = false;
    if (fclose(file)) ok = false;
    return ok;
}
static void inspect_files(void) {
    u32 words[] = {MEDIATYPE_SD, (u32)TITLE, (u32)(TITLE >> 32)};
    FS_Path path = {PATH_BINARY, sizeof words, words};
    FS_Archive archive; Handle dir;
    Result result = FSUSER_OpenArchive(&archive, ARCHIVE_USER_SAVEDATA, path);
    if (R_FAILED(result)) { report("List archive: %08lX\n", (unsigned long)result); return; }
    result = FSUSER_OpenDirectory(&dir, archive, fsMakePath(PATH_ASCII, "/"));
    if (R_SUCCEEDED(result)) {
        for (unsigned i=0; i<64; ++i) {
            FS_DirectoryEntry entry; u32 count = 0;
            result = FSDIR_Read(dir, &count, 1, &entry);
            if (R_FAILED(result) || !count) break;
            char name[128]; unsigned n=0;
            for (; n<sizeof name-1 && entry.name[n]; ++n)
                name[n] = entry.name[n] >= 32 && entry.name[n] < 127 ? (char)entry.name[n] : '?';
            name[n]=0;
            report("File: %s (%llu bytes), attr %lX\n", name,
                   (unsigned long long)entry.fileSize, (unsigned long)entry.attributes);
        }
        FSDIR_Close(dir);
    }
    report("List result: %08lX\n", (unsigned long)result);
    FSUSER_CloseArchive(archive);
}
static void inspect(const char *out) {
    report("Stadium 2: Silver VC inspector v1\n");
    report("READ ONLY. Title %016llX\n", (unsigned long long)TITLE);
    report("System milliseconds: %llu\n", (unsigned long long)osGetTime());
    inspect_files();
    uint8_t *data = malloc(0x10000);
    if (!data) { report("Memory allocation failed\n"); return; }
    uint64_t size=0;
    int32_t result = ps2_vc_snapshot(TITLE, data, 0x10000, &size);
    report("sav.dat: %llu bytes, read %08lX\n", (unsigned long long)size, (unsigned long)result);
    if (!result) {
        char path[512]; snprintf(path, sizeof path, "%s/sav.dat", out);
        bool saved = export_file(path, data, (size_t)size);
        report("SD export + readback: %s\n", saved ? "OK" : "FAILED");
        if (size >= 0x8000) {
            unsigned sum=0;
            for (unsigned i=0x2009; i<0x2d69; ++i) sum += data[i];
            report("GS main checksum: %04X / %04X\n", sum & 0xffff, data[0x2d69] | (data[0x2d6a]<<8));
            report("Save markers: %02X %02X\n", data[0x2008], data[0x2d6b]);
            report("Trainer raw:");
            for (unsigned i=0x200b; i<0x2016; ++i) report(" %02X", data[i]);
            report("\nFooter at 8000 (%llu bytes):\n", (unsigned long long)(size-0x8000));
            for (uint64_t i=0x8000; i<size && i<0x8080; ++i)
                report("%02X%s", data[i], ((i+1)&15) ? " " : "\n");
            if ((size&15) && size<0x8080) report("\n");
        }
    }
    free(data);
    PsrGbInfo rom;
    result = ps2_vc_rom_info(TITLE, &rom);
    report("ROM info: %08lX\n", (unsigned long)result);
    if (!result) report("ROM: %s, ver %u, checksum %04X\n", rom.title, rom.version, rom.global_checksum);
    report("\nOutput: %s\nVC has not been modified. START: exit.\n", out);
}
int main(void) {
    gfxInitDefault(); consoleInit(GFX_BOTTOM, NULL);
    char out[256] = {0}, path[320];
    bool ok = directory("sdmc:/3ds/PokemonStadium2") && directory(ROOT);
    if (ok) {
        ok = false;
        for (unsigned i=1; i<=9999; ++i) {
            snprintf(out, sizeof out, ROOT "/%04u", i);
            if (!mkdir(out,0777)) { ok=true; break; }
            if (errno != EEXIST) break;
        }
    }
    if (ok) {
        snprintf(path, sizeof path, "%s/inspect.log", out);
        log_file=fopen(path,"w");
        if (log_file) { inspect(out); fclose(log_file); log_file=NULL; }
        else printf("Cannot create inspect.log. START: exit.\n");
    } else printf("Cannot create inspection directory. START: exit.\n");
    while (aptMainLoop()) {
        hidScanInput(); if (hidKeysDown() & KEY_START) break;
        gfxFlushBuffers(); gfxSwapBuffers(); gspWaitForVBlank();
    }
    gfxExit(); return 0;
}
