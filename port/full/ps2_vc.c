/* Archive access adapted from Stadium 1's psr_transferpak_3ds.c. */
#include "ps2_vc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool leap(unsigned year) {
    return !(year % 4) && (year % 100 || !(year % 400));
}
bool ps2_vc_gsc_clock_load(PsrGbCart *cart, const uint8_t footer[16], uint64_t now) {
    /* Layout inferred from two independent saves made by the user's VC:
     * 14 06 00 00 00 ... 08 75 A5 AA 1F ... -> 2026-10-18 23:20:08
     * 21 39 01 00 00 ... D5 12 A6 AA 1F ... -> 2026-10-19 01:11:21.
     * The first eight bytes are NOT an elapsed-seconds integer. */
    if (!cart || !footer || !cart->rtc_present || !now || footer[5] || footer[6] || footer[7]) return false;
    uint64_t packed=0;
    for (unsigned i=0;i<8;++i) packed |= (uint64_t)footer[8+i] << (8*i);
    unsigned sec=packed & 63, min=(packed >> 6) & 63, hour=(packed >> 12) & 31;
    unsigned day=(packed >> 17) & 31, month=(packed >> 22) & 15, year=(packed >> 26) & 4095;
    static const unsigned lengths[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if (packed >> 38 || year<2000 || year>2099 || !month || month>12 || !day ||
        day>lengths[month-1]+(month==2 && leap(year)) || hour>23 || min>59 || sec>59) return false;
    uint64_t days=0;
    for (unsigned y=1970;y<year;++y) days += leap(y) ? 366 : 365;
    for (unsigned m=1;m<month;++m) days += lengths[m-1]+(m==2 && leap(year));
    uint64_t stamp=((days+day-1)*24+hour)*3600+min*60+sec;
    /* Reuse register validation, HALT/carry and offline advancement without
     * ever converting or replacing the user's on-disk VC footer. */
    uint8_t tail[48]={0};
    for (unsigned i=0;i<5;++i) tail[i*4]=tail[20+i*4]=footer[i];
    for (unsigned i=0;i<8;++i) tail[40+i]=(uint8_t)(stamp >> (8*i));
    if (!psr_gbcart_rtc_load(cart,tail,sizeof tail,now)) return false;
    /* VC stores one snapshot, not separate live/latched VBA registers. Start
     * both at the restored current time, with a low latch control so the
     * game's initial write of 1 to 6000 takes a fresh snapshot as well. */
    memcpy(cart->rtc_latched,cart->rtc_live,5); cart->rtc_latch=0;
    return true;
}

static struct { uint64_t title; PsrGbGame game; } injected[8];
static unsigned injected_count;
void ps2_vc_set_game(uint64_t title, PsrGbGame game) {
    for (unsigned i = 0; i < injected_count; ++i)
        if (injected[i].title == title) { injected[i].game = game; return; }
    if (injected_count < sizeof injected / sizeof injected[0])
        { injected[injected_count].title = title; injected[injected_count++].game = game; }
}
/* Oro, Plata y Cristal de la Consola Virtual: 0x172600 + 0x100 * (3 * idioma
 * + juego), idiomas en el orden de rom_language (el Oro español es 0x172F00). */
static bool gsc_title(uint64_t title, bool *crystal) {
    /* Versión japonesa: Oro 0x172300, Plata 0x172400, Cristal 0x172500. */
    if (title >= UINT64_C(0x0004000000172300) && title <= UINT64_C(0x0004000000172500) && !(title & 0xff)) {
        *crystal = title == UINT64_C(0x0004000000172500); return true;
    }
    if (title >= UINT64_C(0x0004000000172600) && title <= UINT64_C(0x0004000000173400) && !(title & 0xff)) {
        *crystal = ((title - UINT64_C(0x0004000000172600)) >> 8) % 3 == 2; return true;
    }
    for (unsigned i = 0; i < injected_count; ++i)
        if (injected[i].title == title && injected[i].game >= PSR_GB_GOLD && injected[i].game <= PSR_GB_CRYSTAL) {
            *crystal = injected[i].game == PSR_GB_CRYSTAL; return true;
        }
    return false;
}
bool ps2_vc_gsc_metadata_equal(uint64_t title, const uint8_t *a, const uint8_t *b) {
    bool crystal;
    if (!gsc_title(title, &crystal)) return false;
    /* Lo que ata la partida al reloj de la VC: el bloque opaco del reloj tras
     * la SRAM (que además nunca se escribe), el estado del RTC (0xC60) y, en
     * Oro/Plata, la hora de inicio del juego (wStartDay/Hour/Minute/Second en
     * 0x2044 y su copia en 0x1602). La hora del juego es el RTC menos esa
     * hora de inicio, y solo cambia al reajustar el reloj. El resto del bloque
     * del entrenador (tiempo de juego, último guardado, nombres) cambia al
     * jugar en el GB Tower y se escribe en la VC como en Stadium 1. Comprobado
     * con una partida de Plata jugada en la VC y luego en el GB Tower.
     * Cristal tiene la hora de inicio en el mismo sitio (0x2044) y su copia en
     * 0x1244. Antes se protegía entero su bloque del entrenador
     * (0x2000-0x207F y 0x1200-0x127F), con el tiempo de juego y el reloj del
     * último guardado (0x2048) dentro: todo guardado hecho en la torre iba a
     * .gbtower y la VC no lo veía nunca. Comprobado comparando una partida de
     * la VC con la de .gbtower: hora de inicio igual (día 3, 11:08:04) en las
     * dos copias; cambian 0x2048-0x204B, el tiempo de juego, 0x2059, 0x206C,
     * 0x2070 y sus copias en 0x12xx. */
    if (a[0xc60] != b[0xc60] || memcmp(a+PS2_VC_BYTES,b+PS2_VC_BYTES,16)) return false;
    if (crystal) return !memcmp(a+0x2044,b+0x2044,4) && !memcmp(a+0x1244,b+0x1244,4);
    return !memcmp(a+0x2044,b+0x2044,4) && !memcmp(a+0x1602,b+0x1602,4);
}

/* 0 English, 1 German, 2 French, 3 Spanish, 4 Italian (the order of the
 * RBY title IDs), or 99. Only English GSC is supported. */
static unsigned rom_language(const PsrGbInfo *rom) {
    if (!rom || !rom->destination) return 99;
    const char *name = rom->title;
    unsigned language = 99;
    if (rom->game >= PSR_GB_GOLD && rom->game <= PSR_GB_CRYSTAL) {
        return rom->gsc_language ? rom->gsc_language - 1u : 99;   /* psr_gb_identify */
    }
    if (rom->game != PSR_GB_RED && rom->game != PSR_GB_BLUE && rom->game != PSR_GB_YELLOW) return 99;
    if (rom->game == PSR_GB_YELLOW) {
        if (!strcmp(name, "POKEMON YELLOW")) language = 0;
        else if (!strncmp(name, "POKEMON YELAPS", 14)) {
            static const char codes[] = "EDFSI";
            const char *p = strchr(codes, name[14]);
            /* E English, D German, F French, S Spanish, I Italian. */
            if (p && name[14]) language = (unsigned)(p - codes);
        }
    } else if (rom->rby_language) {
        language = rom->rby_language - 1u;   /* título inglés: lo dice el texto */
    } else {
        static const char *red[] = {"POKEMON RED", "POKEMON ROT", "POKEMON ROUGE", "POKEMON ROJO", "POKEMON ROSSO"};
        static const char *blue[] = {"POKEMON BLUE", "POKEMON BLAU", "POKEMON BLEUE", "POKEMON AZUL", "POKEMON BLU"};
        const char *const *names = rom->game == PSR_GB_RED ? red : blue;
        for (unsigned i = 0; i < 5; ++i) if (!strcmp(name, names[i])) language = i;
    }
    return language;
}
/* Versión japonesa: solo las VC japonesas. Rojo 0x170C00, Verde 0x170D00,
 * Azul 0x170E00, Amarillo 0x170F00; Oro 0x172300, Plata 0x172400, Cristal 0x172500. */
static PsrGbGame jp_vc_game(uint32_t low) {
    switch (low) {
    case 0x00170C00u: return PSR_GB_RED;  case 0x00170D00u: return PSR_GB_GREEN;
    case 0x00170E00u: return PSR_GB_BLUE; case 0x00170F00u: return PSR_GB_YELLOW;
    case 0x00172300u: return PSR_GB_GOLD; case 0x00172400u: return PSR_GB_SILVER;
    case 0x00172500u: return PSR_GB_CRYSTAL;
    default: return PSR_GB_UNKNOWN;
    }
}
PsrGbGame ps2_vc_jp_game(uint64_t title) {
    return (title >> 32) == 0x00040000u ? jp_vc_game((uint32_t)title) : PSR_GB_UNKNOWN;
}
bool ps2_vc_official(uint64_t title) {
    return ps2_vc_jp_game(title) != PSR_GB_UNKNOWN;
}
bool ps2_vc_rom_english(const PsrGbInfo *rom) { return rom_language(rom) == 0; }
bool ps2_vc_matches_rom(uint64_t title, const PsrGbInfo *rom) {
    if (!ps2_vc_official(title) || !rom) return false;
    return rom->destination == 0 && rom->game == ps2_vc_jp_game(title);
    uint32_t low = (uint32_t)title;
    if (low >= 0x00172600u) {
        static const PsrGbGame gsc[] = {PSR_GB_GOLD, PSR_GB_SILVER, PSR_GB_CRYSTAL};
        const unsigned index = (low - 0x00172600u) >> 8;
        return rom->game == gsc[index % 3] && rom_language(rom) == index / 3;
    }
    unsigned index = (low - 0x00171000u) >> 8;
    static const PsrGbGame games[] = {PSR_GB_RED, PSR_GB_BLUE, PSR_GB_YELLOW};
    return rom->game == games[index % 3] && rom_language(rom) == index / 3;
}

#ifdef __3DS__
#include <3ds.h>
#include <dirent.h>
#include <sys/stat.h>

static Result open_archive(uint64_t title, FS_Archive *archive) {
    u32 words[] = {MEDIATYPE_SD, (u32)title, (u32)(title >> 32)};
    FS_Path path = {PATH_BINARY, sizeof words, words};
    return FSUSER_OpenArchive(archive, ARCHIVE_USER_SAVEDATA, path);
}
static int32_t open_save(uint64_t title, u32 mode, size_t expected, FS_Archive *archive, Handle *file) {
    Result result = open_archive(title, archive);
    if (R_FAILED(result)) return result;
    result = FSUSER_OpenFile(file, *archive, fsMakePath(PATH_ASCII, "/sav.dat"), mode, 0);
    if (R_FAILED(result)) { FSUSER_CloseArchive(*archive); return result; }
    u64 bytes = 0;
    result = FSFILE_GetSize(*file, &bytes);
    if (R_SUCCEEDED(result) && bytes != expected) result = PS2_VC_BAD_SIZE;
    if (R_FAILED(result)) { FSFILE_Close(*file); FSUSER_CloseArchive(*archive); return result; }
    return 0;
}
int32_t ps2_vc_snapshot(uint64_t title, uint8_t *data, size_t capacity, uint64_t *size) {
    if (!size) return PS2_VC_BAD_SIZE;
    *size = 0;
    if (!data || !capacity || capacity > UINT32_MAX) return PS2_VC_BAD_SIZE;
    FS_Archive archive; Handle file;
    int32_t result = open_archive(title, &archive);
    if (result) return result;
    result = FSUSER_OpenFile(&file, archive, fsMakePath(PATH_ASCII, "/sav.dat"), FS_OPEN_READ, 0);
    if (R_FAILED(result)) { FSUSER_CloseArchive(archive); return result; }
    u64 bytes = 0;
    result = FSFILE_GetSize(file, &bytes);
    *size = bytes;
    if (R_SUCCEEDED(result) && (!bytes || bytes > capacity)) result = PS2_VC_BAD_SIZE;
    if (R_SUCCEEDED(result)) {
        u32 got = 0;
        result = FSFILE_Read(file, &got, 0, data, (u32)bytes);
        if (R_SUCCEEDED(result)) result = got == bytes ? 0 : PS2_VC_SHORT_IO;
    }
    Result closed = FSFILE_Close(file);
    if (!result && R_FAILED(closed)) result = closed;
    FSUSER_CloseArchive(archive);
    return result;
}
int32_t ps2_vc_read(uint64_t title, uint8_t data[PS2_VC_BYTES]) {
    FS_Archive archive; Handle file;
    int32_t result = open_save(title, FS_OPEN_READ, PS2_VC_BYTES, &archive, &file);
    if (result) return result;
    u32 got = 0;
    result = FSFILE_Read(file, &got, 0, data, PS2_VC_BYTES);
    if (R_SUCCEEDED(result)) result = got == PS2_VC_BYTES ? 0 : PS2_VC_SHORT_IO;
    Result closed = FSFILE_Close(file);
    if (!result && R_FAILED(closed)) result = closed;
    FSUSER_CloseArchive(archive);
    return result;
}
static int32_t read_secure(FS_Archive archive, uint8_t secure[8]) {
    Handle file;
    Result result = FSUSER_OpenFile(&file, archive, fsMakePath(PATH_ASCII,"/SecureValue"), FS_OPEN_READ, 0);
    if (R_FAILED(result)) return result;
    u64 bytes=0; u32 got=0;
    result=FSFILE_GetSize(file,&bytes);
    if (R_SUCCEEDED(result) && bytes!=8) result=PS2_VC_BAD_SIZE;
    if (R_SUCCEEDED(result)) {
        result=FSFILE_Read(file,&got,0,secure,8);
        if (R_SUCCEEDED(result)) result=got==8 ? 0 : PS2_VC_SHORT_IO;
    }
    Result closed=FSFILE_Close(file);
    if (!result && R_FAILED(closed)) result=closed;
    return result;
}
int32_t ps2_vc_read_secure(uint64_t title, uint8_t secure[8]) {
    FS_Archive archive;
    int32_t result=open_archive(title,&archive);
    if (result) return result;
    result=read_secure(archive,secure); FSUSER_CloseArchive(archive); return result;
}
static int32_t write_image(uint64_t title, const uint8_t *expected, const uint8_t *data,
                           size_t bytes, const uint8_t *secure) {
    FS_Archive archive; Handle file;
    int32_t result = open_save(title, FS_OPEN_READ | FS_OPEN_WRITE, bytes, &archive, &file);
    if (result) return result;
    uint8_t *current = malloc(bytes);
    if (!current) { FSFILE_Close(file); FSUSER_CloseArchive(archive); return PS2_VC_UNAVAILABLE; }
    u32 got = 0;
    result = FSFILE_Read(file, &got, 0, current, (u32)bytes);
    if (R_SUCCEEDED(result)) result = got == bytes ? 0 : PS2_VC_SHORT_IO;
    uint8_t actual_secure[8];
    if (!result && secure) {
        result=read_secure(archive,actual_secure);
        if (!result && memcmp(actual_secure,secure,8)) result=PS2_VC_CONFLICT;
    }
    bool same = !result && !memcmp(current, data, bytes);
    if (!result && !same && memcmp(current, expected, bytes)) result = PS2_VC_CONFLICT;
    if (!result && !same) {
        u32 wrote = 0;
        result = FSFILE_Write(file, &wrote, 0, data, PS2_VC_BYTES, FS_WRITE_FLUSH);
        if (R_SUCCEEDED(result)) result = wrote == PS2_VC_BYTES ? 0 : PS2_VC_SHORT_IO;
    }
    Result closed = FSFILE_Close(file);
    if (!result && R_FAILED(closed)) result = closed;
    /* Commit even an identical retry: the preceding attempt might have
     * written the file and failed before committing its archive. */
    if (!result) result = FSUSER_ControlArchive(archive, ARCHIVE_ACTION_COMMIT_SAVE_DATA, NULL, 0, NULL, 0);
    FSUSER_CloseArchive(archive);
    if (R_SUCCEEDED(result)) result = 0;
    if (!result) {
        uint64_t actual=0;
        result = ps2_vc_snapshot(title, current, bytes, &actual);
        if (!result && (actual!=bytes || memcmp(current, data, bytes))) result = PS2_VC_SHORT_IO;
        if (!result && secure) {
            result=ps2_vc_read_secure(title,actual_secure);
            if (!result && memcmp(actual_secure,secure,8)) result=PS2_VC_CONFLICT;
        }
    }
    free(current); return result;
}
int32_t ps2_vc_write(uint64_t title, const uint8_t expected[PS2_VC_BYTES], const uint8_t data[PS2_VC_BYTES]) {
    return write_image(title,expected,data,PS2_VC_BYTES,NULL);
}
int32_t ps2_vc_write_gsc(uint64_t title, const uint8_t expected[PS2_VC_GSC_BYTES],
                        const uint8_t data[PS2_VC_GSC_BYTES], const uint8_t secure[8]) {
    if (!secure || !ps2_vc_gsc_metadata_equal(title,expected,data)) return PS2_VC_CLOCK_CHANGE;
    return write_image(title,expected,data,PS2_VC_GSC_BYTES,secure);
}
static bool find_rom(const char *directory, PsrGbInfo *info, unsigned depth) {
    DIR *dir = opendir(directory); if (!dir) return false;
    bool found = false; struct dirent *entry;
    while (!found && (entry = readdir(dir))) {
        if (entry->d_name[0] == '.') continue;
        char path[512];
        int n = snprintf(path, sizeof path, "%s%s%s", directory,
                         directory[strlen(directory)-1] == '/' ? "" : "/", entry->d_name);
        if (n < 0 || (size_t)n >= sizeof path) continue;
        struct stat st; if (stat(path, &st)) continue;
        if (S_ISDIR(st.st_mode)) { if (depth) found = find_rom(path, info, depth-1); }
        else if (st.st_size >= 0x8000 && st.st_size <= (8 << 20)) {
            FILE *f = fopen(path, "rb"); if (!f) continue;
            uint8_t header[PSR_GB_HEADER_SIZE]; size_t got = fread(header, 1, sizeof header, f);
            fclose(f); found = psr_gb_identify(header, got, info) && info->header_checksum_ok;
        }
    }
    closedir(dir); return found;
}
int32_t ps2_vc_rom_info(uint64_t title, PsrGbInfo *rom) {
    Result result = romfsMountFromTitle(title, MEDIATYPE_SD, "ps2vc");
    if (R_FAILED(result)) return result;
    bool found = find_rom("ps2vc:/", rom, 2);
    romfsUnmount("ps2vc"); return found ? 0 : PS2_VC_UNAVAILABLE;
}
#else
int32_t ps2_vc_read_secure(uint64_t title, uint8_t secure[8]) {
    (void)title; (void)secure; return PS2_VC_UNAVAILABLE;
}
int32_t ps2_vc_write_gsc(uint64_t title, const uint8_t expected[PS2_VC_GSC_BYTES],
                        const uint8_t data[PS2_VC_GSC_BYTES], const uint8_t secure[8]) {
    (void)title; (void)expected; (void)data; (void)secure; return PS2_VC_UNAVAILABLE;
}
int32_t ps2_vc_snapshot(uint64_t title, uint8_t *data, size_t capacity, uint64_t *size) {
    (void)title; (void)data; (void)capacity;
    if (size) *size = 0;
    return PS2_VC_UNAVAILABLE;
}
int32_t ps2_vc_read(uint64_t title, uint8_t data[PS2_VC_BYTES]) {
    (void)title; (void)data; return PS2_VC_UNAVAILABLE;
}
int32_t ps2_vc_write(uint64_t title, const uint8_t expected[PS2_VC_BYTES], const uint8_t data[PS2_VC_BYTES]) {
    (void)title; (void)expected; (void)data; return PS2_VC_UNAVAILABLE;
}
int32_t ps2_vc_rom_info(uint64_t title, PsrGbInfo *rom) {
    (void)title; (void)rom; return PS2_VC_UNAVAILABLE;
}
#endif
