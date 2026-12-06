/* Transfer Pak: RBY/GSC SD and VC. GSC VC Laboratory SRAM writes preserve RTC.
 * Cartridge protocol and archive access adapted from Stadium 1. */
#include "ps2_transferpak.h"
#include "psr_gbcart.h"
#include "ps2_vc.h"
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <time.h>

enum { SLOTS = 2, PATH_BYTES = 512, SAVE_BYTES = 0x8000, FLUSH_MS = 2000 };
typedef struct {
    bool connected, pending, warned;
    PsrGbInfo info;
    PsrGbCart cart;
    PsrTpak pak;
    uint8_t *rom, *ram;
    char rom_path[PATH_BYTES], save_path[PATH_BYTES];
    uint64_t last_change;
    bool vc, writeback, vc_clock_warned, vc_shadow_warned;
    uint64_t title;
    uint8_t *vc_base, *vc_pending;
    char base_path[PATH_BYTES], pending_path[PATH_BYTES], original_path[PATH_BYTES];
    unsigned rtc_bytes;
    size_t vc_bytes;
    bool borrowed;                  /* del otro jugador (red): en memoria, no se guarda */
    void *owner; void (*owner_free)(void *);
    uint8_t vc_secure[8];
    bool read_logged;               /* el registro ya dice que el juego lee este Pak */
} Slot;
static Slot slots[SLOTS];
static Ps2TpakLog logger;
static Ps2TpakStats stats;
static char root_directory[PATH_BYTES];

static void message(const char *fmt, ...) {
    char line[768];
    va_list ap;
    va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    if (logger) logger(line);
}
static bool path_copy(char *out, const char *path) {
    if (!path || strlen(path) >= PATH_BYTES) return false;
    strcpy(out, path); return true;
}
static bool path_join(char *out, const char *root, const char *path) {
    if (path[0] == '/' || path[0] == '\\' || strchr(path, ':')) return path_copy(out, path);
    int n = snprintf(out, PATH_BYTES, "%s%s%s", root,
                     root[0] && root[strlen(root)-1] != '/' ? "/" : "", path);
    return n >= 0 && n < PATH_BYTES;
}
/* Files are compared by filesystem identity as well as path, including aliases
 * (a/../b, relative/absolute paths, hard links). One save cannot occupy two Paks. */
static bool normalized_path(const char *path, char out[PATH_BYTES*2]) {
    char buf[PATH_BYTES*2], cwd[PATH_BYTES];
    bool absolute = path[0] == '/' || path[0] == '\\' || strchr(path, ':');
    if (!absolute && !getcwd(cwd, sizeof cwd)) return false;
    int len = snprintf(buf, sizeof buf, "%s%s%s", absolute ? "" : cwd, absolute ? "" : "/", path);
    if (len < 0 || (size_t)len >= sizeof buf) return false;
    for (char *p = buf; *p; ++p) { if (*p == '\\') *p = '/'; *p = (char)tolower((unsigned char)*p); }
    char *parts[PATH_BYTES]; unsigned count = 0;
    for (char *p = strtok(buf, "/"); p; p = strtok(NULL, "/")) {
        if (!strcmp(p, ".")) continue;
        if (!strcmp(p, "..")) { if (count) --count; continue; }
        parts[count++] = p;
    }
    char *p = out;
    for (unsigned i = 0; i < count; ++i) { *p++ = '/'; size_t n = strlen(parts[i]); memcpy(p, parts[i], n); p += n; }
    *p = 0; return true;
}
static bool same_file(const char *a, const char *b) {
    if (!strcasecmp(a, b)) return true;
    char na[PATH_BYTES*2], nb[PATH_BYTES*2];
    if (normalized_path(a, na) && normalized_path(b, nb) && !strcmp(na, nb)) return true;
    struct stat sa, sb;
    return stat(a, &sa) == 0 && stat(b, &sb) == 0 && sa.st_ino && sb.st_ino &&
           sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
}
static bool save_uses(const char *save, const char *path) {
    char candidate[PATH_BYTES+8];
    const char *suffix[] = {"", ".tmp", ".bak"};
    for (unsigned i = 0; i < 3; ++i) {
        snprintf(candidate, sizeof candidate, "%s%s", save, suffix[i]);
        if (same_file(candidate, path)) return true;
    }
    return false;
}
/* Las partidas van en <raíz>/gb/saves: las de la VC (VC-<título>.sav y sus
 * archivos internos) y los .sav de las ROM de <raíz>/gb. La carpeta gb queda
 * para las ROM y la BIOS. Las ROM de otras carpetas (sdmc:/roms/gb...) siguen
 * con su .sav al lado, que otros emuladores comparten. */
static bool gb_dirs(char gb[PATH_BYTES], char saves[PATH_BYTES]) {
    return root_directory[0] && path_join(gb, root_directory, "gb") && path_join(saves, gb, "saves");
}
/* Un archivo directamente en gb/ pasa a gb/saves/ con el mismo nombre. */
static bool saves_path(const char *path, char out[PATH_BYTES]) {
    char gb[PATH_BYTES], sv[PATH_BYTES], dir[PATH_BYTES];
    if (!path_copy(out, path)) return false;
    const char *slash = strrchr(path, '/'), *back = strrchr(path, '\\');
    if (back && (!slash || back > slash)) slash = back;
    if (!slash || !gb_dirs(gb, sv)) return true;
    memcpy(dir, path, (size_t)(slash - path)); dir[slash - path] = 0;
    if (!same_file(dir, gb)) return true;
    return path_join(out, sv, slash + 1);
}
/* Una vez al iniciar: lo que haya de partidas suelto en gb/ (cualquier nombre
 * con ".sav": .sav, .sav.bak, VC-...sav.base, .gbtower...) se mueve a
 * gb/saves/ si allí no hay ya uno con ese nombre. */
static void migrate_saves(void) {
    char gb[PATH_BYTES], sv[PATH_BYTES], src[PATH_BYTES], dst[PATH_BYTES];
    if (!gb_dirs(gb, sv)) return;
    DIR *d = opendir(gb);
    if (!d) return;
    enum { MAX_MOVES = 256, NAME_BYTES = 256 };
    static char names[MAX_MOVES][NAME_BYTES];
    unsigned count = 0, moved = 0;
    for (struct dirent *e; (e = readdir(d)) && count < MAX_MOVES;) {
        char lower[NAME_BYTES]; size_t n = strlen(e->d_name);
        if (n >= NAME_BYTES) continue;
        for (size_t i = 0; i <= n; ++i) lower[i] = (char)tolower((unsigned char)e->d_name[i]);
        if (strstr(lower, ".sav")) strcpy(names[count++], e->d_name);
    }
    closedir(d);   /* se renombra después: no mientras se recorre la carpeta */
    if (count && mkdir(sv, 0777) && errno != EEXIST) return;
    for (unsigned i = 0; i < count; ++i) {
        struct stat st;
        if (!path_join(src, gb, names[i]) || !path_join(dst, sv, names[i])) continue;
        if (stat(src, &st) || !S_ISREG(st.st_mode) || !stat(dst, &st)) continue;
        if (!rename(src, dst)) moved++;
    }
    if (moved) message("TPAK: %u archivos de partidas movidos a %s", moved, sv);
}
bool ps2_tpak_sd_save_path(const char *rom_path, char *out, size_t size) {
    char save[PATH_BYTES], moved[PATH_BYTES];
    if (!path_copy(save, rom_path)) return false;
    char *dot = strrchr(save, '.'), *slash = strrchr(save, '/');
    if (!dot || (slash && dot < slash) || (size_t)(dot - save) + 5 > PATH_BYTES) return false;
    strcpy(dot, ".sav");
    if (!saves_path(save, moved) || strlen(moved) >= size) return false;
    strcpy(out, moved);
    return true;
}
static bool whole_save(const uint8_t *ram) {
    uint8_t sum = 0;
    for (unsigned i = 0x2598; i < 0x3523; ++i) sum = (uint8_t)(sum + ram[i]);
    return (uint8_t)(sum ^ 0xffu) == ram[0x3523];
}
static bool gen2(PsrGbGame game) { return game >= PSR_GB_GOLD && game <= PSR_GB_CRYSTAL; }
static bool cartridge_save_valid(const PsrGbInfo *info, const uint8_t *ram) {
    /* Versión japonesa: las partidas japonesas guardan la suma de comprobación
     * en otro sitio que las internacionales. El juego japonés la comprueba al
     * leer el cartucho; el port no (una partida vacía también vale). */
    (void)info; (void)ram; return true;
    if (!gen2(info->game)) return whole_save(ram);
    unsigned end = info->game == PSR_GB_CRYSTAL ? 0x2b83 : 0x2d69;
    unsigned check = info->game == PSR_GB_CRYSTAL ? 0x2d0d : 0x2d69;
    unsigned sum = 0;
    for (unsigned i = 0x2009; i < end; ++i) sum += ram[i];
    return ram[0x2008] == 0x63 && ram[check+2] == 0x7f &&
           (sum & 0xffff) == (unsigned)(ram[check] | (ram[check+1] << 8));
}
uint64_t (*ps2_tpak_clock_hook)(void);
static uint64_t real_seconds(void);
static uint64_t wall_seconds(void) { return ps2_tpak_clock_hook ? ps2_tpak_clock_hook() : real_seconds(); }
uint64_t ps2_tpak_wall(void) { return real_seconds(); }
static uint64_t real_seconds(void) {
#ifndef __3DS__
    /* PC: PS2FULL_FIXED_TIME=segundos fija el reloj (reproducción determinista). */
    const char *fixed = getenv("PS2FULL_FIXED_TIME");
    if (fixed) return strtoull(fixed, NULL, 10);
#endif
    time_t now = time(NULL); return now > 0 ? (uint64_t)now : 0;
}
/* Keep SRAM and clock in one atomic battery image. Unknown RTC/VC tails are
 * rejected, never silently truncated to a raw 32 KiB save. */
static bool read_cart_save(const char *path, Slot *s) {
    if (!gen2(s->info.game)) {
        FILE *f = fopen(path, "rb"); if (!f) return false;
        size_t n = fread(s->ram, 1, SAVE_BYTES, f);
        bool ok = n == SAVE_BYTES && fgetc(f) == EOF && !ferror(f);
        if (fclose(f)) ok = false;
        return ok && whole_save(s->ram);
    }
    FILE *f = fopen(path, "rb"); if (!f) return false;
    uint8_t tail[49];
    size_t n = fread(s->ram, 1, SAVE_BYTES, f), extra = fread(tail, 1, sizeof tail, f);
    bool ok = n == SAVE_BYTES && (extra == 44 || extra == 48) && !ferror(f);
    if (fclose(f)) ok = false;
    if (!ok || !cartridge_save_valid(&s->info, s->ram) ||
        !psr_gbcart_rtc_load(&s->cart, tail, extra, wall_seconds())) return false;
    s->rtc_bytes = (unsigned)extra;
    return true;
}
static bool read_save(const char *path, uint8_t *ram, size_t bytes, const PsrGbInfo *info) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(ram, 1, bytes, f);
    int extra = fgetc(f);
    bool ok = n == bytes && extra == EOF && !ferror(f);
    if (fclose(f)) ok = false;
    return ok && cartridge_save_valid(info, ram);
}
/* Fully write a new file before renaming anything. FAT cannot replace an
 * existing file with rename: retain the previous complete save as .bak.
 * On failure after rotation, startup recovers .bak without truncating it. */
static bool commit_parts_keep(const char *path, const uint8_t *ram, size_t bytes, const uint8_t *tail, size_t tail_size, bool keep_bak) {
    char tmp[PATH_BYTES+8], bak[PATH_BYTES+8];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    snprintf(bak, sizeof bak, "%s.bak", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(ram, 1, bytes, f) == bytes;
    if (tail_size && fwrite(tail, 1, tail_size, f) != tail_size) ok = false;
    if (fflush(f)) ok = false;
    if (fclose(f)) ok = false;
    if (!ok) return false;
    struct stat st;
    if (stat(path, &st) == 0) {
        if (remove(bak) && errno != ENOENT) return false;
        if (rename(path, bak)) return false;
    } else if (errno != ENOENT) return false;
    if (rename(tmp, path)) return false;
    if (!keep_bak) remove(bak);
    return true;
}
static bool commit_parts(const char *path, const uint8_t *ram, size_t bytes, const uint8_t *tail, size_t tail_size) {
    return commit_parts_keep(path, ram, bytes, tail, tail_size, true);
}
/* Archivos internos de la VC (.base, .original, .secure, .secure.original,
 * .pending, .gbtower): sin .bak al terminar. Se rehacen desde la VC o solo se
 * escriben una vez; su .bak era una copia más por juego en la carpeta gb. Si
 * la escritura se corta, recover_save aún encuentra el .tmp o el .bak de ese
 * momento. La partida (.sav) conserva su .bak. */
static bool commit_aux(const char *path, const uint8_t *data, size_t bytes) {
    return commit_parts_keep(path, data, bytes > SAVE_BYTES ? SAVE_BYTES : bytes,
                             bytes > SAVE_BYTES ? data+SAVE_BYTES : NULL, bytes > SAVE_BYTES ? bytes-SAVE_BYTES : 0, false);
}
static bool commit_image(const char *path, const uint8_t *ram, const uint8_t *tail, size_t tail_size) {
    return commit_parts(path,ram,SAVE_BYTES,tail,tail_size);
}
static bool commit_vc_image(const char *path, const uint8_t *data, size_t bytes) {
    return commit_image(path, data, bytes > SAVE_BYTES ? data+SAVE_BYTES : NULL, bytes-SAVE_BYTES);
}
static int read_small(const char *path, uint8_t data[8]) {
    FILE *f=fopen(path,"rb"); if (!f) return errno==ENOENT ? 0 : -1;
    bool ok=fread(data,1,8,f)==8 && fgetc(f)==EOF && !ferror(f);
    if (fclose(f)) ok=false;
    return ok ? 1 : -1;
}

static bool connect_image(unsigned index, const char *rom_path, const char *save_path, const uint8_t *initial) {
    if (index >= SLOTS || slots[index].connected || !rom_path || !save_path) return false;
    Slot *s = &slots[index];
    Slot *other = &slots[index ^ 1u];
    memset(s, 0, sizeof *s);
    if (!path_copy(s->rom_path, rom_path) || !path_copy(s->save_path, save_path)) return false;
    char tmp[PATH_BYTES+8], bak[PATH_BYTES+8];
    snprintf(tmp, sizeof tmp, "%s.tmp", save_path); snprintf(bak, sizeof bak, "%s.bak", save_path);
    if (other->connected && (save_uses(other->save_path, save_path) || save_uses(other->save_path, tmp) ||
                             save_uses(other->save_path, bak))) {
        message("TPAK %u: la partida ya esta en el otro Pak", index+1); return false;
    }
    /* Neither an explicit save path nor its transaction files may overwrite
     * either ROM (including the other slot's cartridge). */
    if (save_uses(save_path, rom_path) ||
        (other->connected && (save_uses(save_path, other->rom_path) || save_uses(other->save_path, rom_path)))) {
        message("TPAK %u: rutas de ROM/partida solapadas", index+1); return false;
    }
    FILE *f = fopen(rom_path, "rb");
    if (!f) { message("TPAK %u: no se puede abrir ROM %s", index+1, rom_path); return false; }
    bool ok = !fseek(f, 0, SEEK_END);
    long size = ok ? ftell(f) : -1;
    ok = size >= 0x8000 && size <= (8 << 20) && !fseek(f, 0, SEEK_SET);
    uint8_t *rom = ok ? malloc((size_t)size) : NULL;
    ok = rom && fread(rom, 1, (size_t)size, f) == (size_t)size;
    if (fclose(f)) ok = false;
    PsrGbInfo info;
    if (ok) { ok = psr_gb_identify(rom, (size_t)size, &info); psr_gb_detect_language(rom, (size_t)size, &info); }
    if (ok) ok = info.header_checksum_ok &&
                 info.rom_size == (size_t)size;
    if (!ok) { message("TPAK %u: ROM incompleta o cabecera no valida", index+1); free(rom); return false; }
    if ((info.game != PSR_GB_RED && info.game != PSR_GB_BLUE && info.game != PSR_GB_YELLOW &&
         info.game != PSR_GB_GREEN && !gen2(info.game)) ||
        /* Versión japonesa: solo cartuchos japoneses (destino 0x14A = 0); el
         * formato de partida es el japonés. */
        info.destination || info.ram_size != SAVE_BYTES ||
        (info.mbc != PSR_MBC3 && info.mbc != PSR_MBC5) || !info.battery ||
        (gen2(info.game) && !info.rtc)) {
        message("TPAK %u: cartucho no admitido (RGBY / Oro / Plata / Cristal japoneses)", index+1);
        free(rom); return false;
    }
    /* Only VC callers supply an initial image. Keep its opaque suffix in the
     * same buffer for SD backup/shadow; never expose it as cartridge SRAM. */
    size_t image_bytes = initial && gen2(info.game) ? PS2_VC_GSC_BYTES : SAVE_BYTES;
    uint8_t *ram = malloc(image_bytes);
    if (!ram) { free(rom); return false; }
    s->info = info; s->ram = ram;
    psr_gbcart_init(&s->cart, rom, (size_t)size, ram, SAVE_BYTES, info.mbc);
    struct stat st;
    if (initial) {
        memcpy(ram, initial, image_bytes);
        if (gen2(info.game)) {
            ok=ps2_vc_gsc_clock_load(&s->cart,initial+SAVE_BYTES,wall_seconds());
            if (!ok) message("TPAK %u: formato de reloj VC invalido/desconocido; se conserva la partida",index+1);
        }
    }
    else if (stat(save_path, &st) != 0) {
        /* Recover only if the canonical name is absent, as after interrupted
         * rotation. An existing invalid save requires explicit user repair. */
        if (errno != ENOENT) ok = false;
        else if (read_cart_save(bak, s)) { message("TPAK %u: recuperada copia %s", index+1, bak); s->pending = true; }
        else {
            /* Versión japonesa: sin partida, el cartucho empieza vacío (y con el
             * reloj a cero en Oro/Plata/Cristal); se escribe al guardar. */
            memset(ram, 0, SAVE_BYTES);
            if (gen2(info.game)) {
                uint8_t tail[48] = {0};
                const uint64_t now = wall_seconds();
                for (unsigned i = 0; i < 8; ++i) tail[40+i] = (uint8_t)(now >> (8*i));
                ok = psr_gbcart_rtc_load(&s->cart, tail, sizeof tail, now);
                s->rtc_bytes = 48;
            }
            /* La carpeta de partidas (gb/saves) puede no existir todavía. */
            char dir[PATH_BYTES]; snprintf(dir, sizeof dir, "%s", save_path);
            char *slash = strrchr(dir, '/');
            if (slash) { *slash = 0; mkdir(dir, 0777); }
            if (ok) message("TPAK %u: sin partida; cartucho vacio (se crea %s al guardar)", index+1, save_path);
        }
    } else ok = read_cart_save(save_path, s);
    if (!ok) {
        message("TPAK %u: partida/checksum invalido%s: %s", index+1,
                gen2(info.game) ? " o falta trailer RTC VBA/BGB de 44/48 bytes" : " (32 KiB)", save_path);
        free(rom); free(ram); memset(s, 0, sizeof *s); return false;
    }
    /* Same heuristic as Stadium 1: a western RBY save keeps the current
     * map's seven-byte tileset header. A different ROM release may place it
     * elsewhere and break GB Tower. This catches mismatches, not every hack. */
    const uint8_t *header = ram + 0x27d7;
    if (!gen2(info.game) && header[0] && header[0] <= 0x3f) {
        bool fits = false;
        for (size_t i = 0; i + 7 <= (size_t)size; ++i)
            if (!memcmp(rom+i, header, 7)) { fits = true; break; }
        if (!fits) {
            message("TPAK %u: partida y ROM de versiones/idiomas distintos", index+1);
            free(rom); free(ram); memset(s, 0, sizeof *s); return false;
        }
    }
    psr_gb_present_english_title(rom, (size_t)size, info.game);
    s->info = info; s->rom = rom; s->ram = ram;
    s->cart.ram_dirty = s->pending;
    psr_tpak_reset(&s->pak, &s->cart);
    s->connected = true;
    message("TPAK %u: %s, ROM %ld bytes, SRAM 32768, partida %s", index+1, info.title, size, save_path);
    if (s->rtc_bytes) message("TPAK %u: RTC MBC3 restaurado, trailer %u bytes (SRAM+RTC se guardan juntos)", index+1, s->rtc_bytes);
    return true;
}

bool ps2_tpak_connect(unsigned index, const char *rom_path, const char *save_path) {
    return connect_image(index, rom_path, save_path, NULL);
}
static void discard_slot(unsigned index) {
    Slot *s = &slots[index];
    if (s->owner) { if (s->owner_free) s->owner_free(s->owner); }
    else free(s->rom);
    free(s->ram); free(s->vc_base); free(s->vc_pending);
    memset(s, 0, sizeof *s);
}
static int optional_save(const char *path, uint8_t *data, size_t bytes, const PsrGbInfo *info) {
    struct stat st;
    if (stat(path, &st)) return errno == ENOENT ? 0 : -1;
    return read_save(path, data, bytes, info) ? 1 : -1;
}
static int recover_save(const char *path, uint8_t *data, size_t bytes, const PsrGbInfo *info) {
    int result = optional_save(path, data, bytes, info);
    if (result) return result;
    char backup[PATH_BYTES+16];
    snprintf(backup, sizeof backup, "%s.bak", path);
    result = optional_save(backup, data, bytes, info);
    if (result) return result;
    snprintf(backup, sizeof backup, "%s.tmp", path);
    return optional_save(backup, data, bytes, info);
}
static bool connect_vc(unsigned index, const char *rom_path, uint64_t title, bool writeback) {
    if (index >= SLOTS || slots[index].connected ||
        (slots[index^1u].connected && slots[index^1u].vc && slots[index^1u].title == title)) {
        message("TPAK: la misma VC no puede ocupar dos slots"); return false;
    }
    FILE *f = fopen(rom_path, "rb"); if (!f) return false;
    static uint8_t header[PSR_GB_LANGUAGE_BYTES]; size_t got = fread(header, 1, sizeof header, f); fclose(f);
    PsrGbInfo info, installed;
    /* Una VC inyectada (otro ID de título) se reconoce por la ROM de su RomFS,
     * que tiene que ser inglesa y la misma que la de la SD. */
    const bool official = ps2_vc_official(title);
    if (psr_gb_identify(header, got, &info)) psr_gb_detect_language(header, got, &info);
    if (!info.logo_ok || (official && !ps2_vc_matches_rom(title, &info))) {
        message("TPAK %u: titulo VC, juego o idioma no coinciden con la ROM", index+1); return false;
    }
    int32_t meta = ps2_vc_rom_info(title, &installed);
    if (!official && (meta || !ps2_vc_rom_english(&installed))) {
        message("TPAK %u: VC %016llX sin ROM inglesa de Pokemon reconocible (%08X)", index+1,
                (unsigned long long)title, (unsigned)meta);
        return false;
    }
    if (!meta && !psr_gb_same_cartridge(&info, &installed)) {
        message("TPAK %u: ROM y VC de revisiones distintas", index+1); return false;
    }
    if (!official) ps2_vc_set_game(title, info.game);
    if (meta) message("TPAK %u: cabecera RomFS no disponible (%08X); validacion por titulo/idioma y formato de partida", index+1, (unsigned)meta);
    size_t image_bytes = gen2(info.game) ? PS2_VC_GSC_BYTES : SAVE_BYTES;
    uint8_t *live = malloc(image_bytes), *base = malloc(image_bytes), *copy = malloc(image_bytes), *pending = malloc(image_bytes);
    bool connected = false, ok = false;
    uint8_t secure[8]={0};
    if (!live || !base || !copy || !pending) goto done;
    int32_t result;
    if (gen2(info.game)) {
        uint64_t got_bytes = 0;
        result = ps2_vc_snapshot(title, live, image_bytes, &got_bytes);
        if (!result && got_bytes != image_bytes) result = PS2_VC_BAD_SIZE;
    } else result = ps2_vc_read(title, live);
    if (result || !cartridge_save_valid(&info, live)) {
        message("TPAK %u: VC %016llX ilegible/checksum invalido (%08X)", index+1, (unsigned long long)title, (unsigned)result); goto done;
    }
    if (gen2(info.game) && writeback && (result=ps2_vc_read_secure(title,secure))) {
        message("TPAK %u: no se puede respaldar SecureValue (%08X)",index+1,(unsigned)result); goto done;
    }
    char directory[PATH_BYTES], cache[PATH_BYTES], base_path[PATH_BYTES], pending_path[PATH_BYTES], original[PATH_BYTES];
    if (!path_join(cache, root_directory, "gb") || (mkdir(cache, 0777) && errno != EEXIST)) goto done;
    if (!path_join(directory, cache, "saves")) goto done;
    if (mkdir(directory, 0777) && errno != EEXIST) goto done;
    int n = snprintf(cache, sizeof cache, "%s/VC-%016llX.sav", directory, (unsigned long long)title);
    if (n < 0 || n >= PATH_BYTES-20) goto done;
    memcpy(base_path, cache, (size_t)n); memcpy(base_path+n, ".base", 6);
    memcpy(pending_path, cache, (size_t)n); memcpy(pending_path+n, ".pending", 9);
    memcpy(original, cache, (size_t)n); memcpy(original+n, ".original", 10);
    char secure_path[PATH_BYTES], secure_original[PATH_BYTES];
    memcpy(secure_path,cache,(size_t)n); memcpy(secure_path+n,".secure",8);
    memcpy(secure_original,cache,(size_t)n); memcpy(secure_original+n,".secure.original",17);
    const char *outputs[]={cache,base_path,pending_path,original,secure_path,secure_original};
    Slot *other=&slots[index^1u];
    unsigned output_count=gen2(info.game) && writeback ? 6 : 4;
    for (unsigned j=0;j<output_count;++j) {
        if (save_uses(outputs[j],rom_path) || (other->connected &&
            (save_uses(outputs[j],other->rom_path) || save_uses(outputs[j],other->save_path) ||
             save_uses(other->save_path,outputs[j])))) {
            message("TPAK %u: respaldo VC solapado con ROM/partida",index+1); goto done;
        }
    }
    struct stat cache_stat;
    bool cache_missing = stat(cache, &cache_stat) != 0;
    int have_base = recover_save(base_path, base, image_bytes, &info);
    int have_copy = recover_save(cache, copy, image_bytes, &info);
    /* Pending backups are intentionally not recovered: .pending is removed
     * after a confirmed write; its old .bak must not resurrect an old target. */
    int have_pending = optional_save(pending_path, pending, image_bytes, &info);
    if (have_base < 0 || have_copy < 0 || have_pending < 0) {
        message("TPAK %u: copia/metadata VC incompleta; se conservan los archivos", index+1); goto done;
    }
    uint8_t *chosen = live;
    if (have_pending) {
        if (gen2(info.game)) {
            uint8_t saved_secure[8];
            if (!writeback || !have_base || read_small(secure_path,saved_secure)!=1 ||
                memcmp(secure,saved_secure,8) || !ps2_vc_gsc_metadata_equal(title,base,pending)) {
                message("TPAK %u: escritura GSC VC pendiente incompatible; se conservan respaldos",index+1); goto done;
            }
        }
        if (memcmp(live, pending, image_bytes) && (!have_base || memcmp(live, base, image_bytes))) {
            message("TPAK %u: escritura VC interrumpida o VC cambiada; conservar .original/.base/.pending para recuperar", index+1); goto done;
        }
        chosen = pending;
        message("TPAK %u: recuperada una escritura VC pendiente", index+1);
    } else if (gen2(info.game) && writeback) {
        /* Enabling GSC writeback starts from VC, never publishes an older
         * read-only shadow implicitly. Its previous image remains in .bak. */
        chosen=live;
        /* Lo guardado jugando en el GB Tower que la VC no admite (flush_vc) está
         * en <copia>.gbtower: se sigue desde ahí mientras la VC no haya cambiado
         * desde la sesión anterior (.base). Si cambió, manda la VC y la copia
         * del GB Tower se aparta como .gbtower.old. */
        char shadow[PATH_BYTES+16], old[PATH_BYTES+24];
        snprintf(shadow, sizeof shadow, "%s.gbtower", cache);
        snprintf(old, sizeof old, "%s.gbtower.old", cache);
        int have_shadow = recover_save(shadow, pending, image_bytes, &info);   /* sin .pending: búfer libre */
        /* "Cambió" quiere decir que se jugó en la VC: los bancos 1-3, donde va
         * la partida. El banco 0 es memoria de trabajo de Oro/Plata (Stadium y
         * el arranque del juego lo tocan, y esas escrituras sí llegan a la VC)
         * y detrás va el reloj; con ellos la copia del GB Tower se apartaba
         * en cada arranque sin haber jugado en la VC. */
        const bool vc_played = have_base && memcmp(live + 0x2000, base + 0x2000, SAVE_BYTES - 0x2000);
        if (have_shadow > 0 && have_base && memcmp(live, base, image_bytes) && !vc_played)
            message("TPAK %u: la VC solo cambio en el banco 0 o el reloj; se sigue con la partida del GB Tower", index+1);
        if (have_shadow > 0 && have_base && !vc_played) {
            chosen = pending;
            message("TPAK %u: se continua la partida guardada en el GB Tower (%s); la VC no tiene esos cambios", index+1, shadow);
        } else if (have_shadow > 0) {
            remove(old);
            if (!rename(shadow, old))
                message("TPAK %u: la VC cambio desde la ultima sesion; se usa la VC y la partida del GB Tower queda en %s", index+1, old);
        }
    } else if (have_base && have_copy && !memcmp(live, base, image_bytes)) chosen = copy;
    else if (have_copy && memcmp(live, copy, image_bytes))
        message("TPAK %u: la VC cambio desde la copia SD; se usa la partida actual de VC", index+1);
    /* El bloque del reloj tras la SRAM es de la VC: lo reescribe cada vez que
     * se abre el juego y el port nunca lo escribe. Una copia del SD (la del GB
     * Tower) lleva el de una sesión anterior; con él, la VC rechazaba para
     * siempre las escrituras (metadata_equal) y el reloj arrancaba atrasado. */
    if (gen2(info.game) && chosen != live && memcmp(chosen+SAVE_BYTES, live+SAVE_BYTES, image_bytes-SAVE_BYTES)) {
        memcpy(chosen+SAVE_BYTES, live+SAVE_BYTES, image_bytes-SAVE_BYTES);
        message("TPAK %u: reloj de la VC actualizado en la partida del SD", index+1);
    }
    if (!connect_image(index, rom_path, cache, chosen)) goto done;
    connected = true;
    /* Validate the ROM/save pair before creating or rotating any backups. */
    int have_original = recover_save(original, base, image_bytes, &info);
    struct stat original_stat;
    if (have_original < 0 ||
        (!have_original && !commit_aux(original, live, image_bytes)) ||
        (have_original && stat(original, &original_stat) && !commit_aux(original, base, image_bytes))) goto done;
    if (gen2(info.game) && writeback) {
        uint8_t previous[8]; int have_secure=read_small(secure_original,previous);
        if (have_secure<0 || (!have_secure && !commit_aux(secure_original,secure,8)) ||
            (!have_pending && !commit_aux(secure_path,secure,8))) goto done;
    }
    if ((cache_missing || !have_copy || memcmp(copy, chosen, image_bytes)) && !commit_vc_image(cache, chosen, image_bytes)) goto done;
    /* Pending may have selected a target newer than VC. Base always records
     * the actual VC image, never the newer read-only SD shadow. */
    if (!commit_aux(base_path, live, image_bytes)) goto done;
    /* Los .bak de los archivos internos de versiones anteriores sobran. */
    {
        static const char *const aux[] = {".base", ".original", ".secure", ".secure.original", ".pending", ".gbtower"};
        char stale[PATH_BYTES+32];
        for (unsigned j = 0; j < sizeof aux / sizeof aux[0]; ++j) {
            snprintf(stale, sizeof stale, "%s%s.bak", cache, aux[j]);
            remove(stale);
        }
    }
    if (have_pending && !gen2(info.game) && remove(pending_path)) goto done;
    Slot *s = &slots[index];
    s->vc = true; s->writeback = writeback; s->title = title; s->vc_base = live; live = NULL; s->vc_bytes = image_bytes;
    strcpy(s->base_path, base_path); strcpy(s->pending_path, pending_path); strcpy(s->original_path, original);
    memcpy(s->vc_secure,secure,8);
    if (gen2(info.game) && have_pending) {
        s->vc_pending=malloc(image_bytes); if (!s->vc_pending) goto done;
        memcpy(s->vc_pending,pending,image_bytes);
    }
    s->cart.ram_dirty = writeback && memcmp(s->ram, s->vc_base, SAVE_BYTES);
    if (s->vc_pending) s->cart.ram_dirty=true;
    s->pending = s->cart.ram_dirty;
    message("TPAK %u: partida de VC %016llX, escritura VC %s; copia %s", index+1,
            (unsigned long long)title, writeback ? "ACTIVADA" : "desactivada", cache);
    if (gen2(info.game)) message("TPAK %u: GSC VC: %s; lectura RTC restaurada, escritura de reloj bloqueada, SecureValue conservado", index+1,
                                writeback ? "escritura SRAM activada" : "solo lectura");
    ok = true;
done:
    if (connected && !ok) { message("TPAK %u: no se pudo preparar el respaldo VC", index+1); discard_slot(index); }
    free(live); free(base); free(copy); free(pending); return ok;
}

/* El último guardado para el menú (ps2_tpak_save_event): lo escribe el hilo
 * de las partidas y lo lee el del menú; el número va el último. */
static volatile unsigned save_seq, save_slot; static volatile int save_kind;
static void save_event(unsigned index, int kind) {
    save_slot = index; save_kind = kind; __sync_synchronize(); ++save_seq;
}
unsigned ps2_tpak_save_event(unsigned *slot, int *kind) {
    const unsigned seq = save_seq; __sync_synchronize();
    if (slot) *slot = save_slot;
    if (kind) *kind = save_kind;
    return seq;
}
/* `ram` is a copy of s->ram taken under the save lock (ps2_tpak_flush). */
static bool flush_vc(Slot *s, unsigned index, const uint8_t *ram) {
    if (!s->writeback) {
        if (!commit_vc_image(s->save_path, ram, s->vc_bytes)) return false;
        message("TPAK %u: cambios en copia SD; VC sin modificar", index+1);
        save_event(index, PS2_TPAK_SAVED_SD_ONLY); return true;
    }
    if (gen2(s->info.game) && !ps2_vc_gsc_metadata_equal(s->title,s->vc_base,ram)) {
        /* Jugar en el GB Tower cambia el bloque de entrenador/tiempo/reloj, que
         * la VC no admite: la partida va a <copia>.gbtower, sin tocar la VC ni
         * bloquear la salida. Aparte de la copia, que el arranque reescribe
         * desde la VC. */
        char path[PATH_BYTES+16];
        snprintf(path, sizeof path, "%s.gbtower", s->save_path);
        if (!commit_aux(path, ram, s->vc_bytes)) return false;
        if (!s->vc_shadow_warned)
            message("TPAK %u: la VC rechaza el cambio de reloj/metadatos GSC; partida guardada en %s, VC intacta", index+1, path);
        s->vc_shadow_warned = true;
        save_event(index, PS2_TPAK_SAVED_SD_CLOCK);
        return true;
    }
    for (;;) {
        if (!s->vc_pending) {
            /* The game's detection can write and restore the same bytes. */
            if (!memcmp(ram, s->vc_base, s->vc_bytes)) return commit_vc_image(s->save_path, ram, s->vc_bytes);
            s->vc_pending = malloc(s->vc_bytes); if (!s->vc_pending) return false;
            memcpy(s->vc_pending, ram, s->vc_bytes);
        }
        if (!commit_vc_image(s->save_path, s->vc_pending,s->vc_bytes) ||
            !commit_aux(s->pending_path, s->vc_pending,s->vc_bytes)) return false;
        int32_t result = gen2(s->info.game) ? ps2_vc_write_gsc(s->title,s->vc_base,s->vc_pending,s->vc_secure) :
                                            ps2_vc_write(s->title, s->vc_base, s->vc_pending);
        if (result) {
            if (!s->warned) message("TPAK %u: no se pudo escribir VC (%08X); respaldo y .pending conservados", index+1, (unsigned)result);
            if (!s->warned) save_event(index, PS2_TPAK_SAVE_FAILED);
            return false;
        }
        if (!commit_aux(s->base_path, s->vc_pending,s->vc_bytes)) return false;
        memcpy(s->vc_base, s->vc_pending,s->vc_bytes);
        if (remove(s->pending_path)) return false;
        free(s->vc_pending); s->vc_pending = NULL;
        message("TPAK %u: escritura VC confirmada y verificada", index+1);
        save_event(index, PS2_TPAK_SAVED_VC);
        if (gen2(s->info.game)) {
            /* La VC ya tiene la partida: la copia del GB Tower de cuando la VC la
             * rechazaba haría volver atrás en el próximo arranque. */
            char shadow[PATH_BYTES+16];
            snprintf(shadow, sizeof shadow, "%s.gbtower", s->save_path);
            if (!remove(shadow)) message("TPAK %u: la copia %s ya no hace falta; borrada", index+1, shadow);
        }
        if (!memcmp(ram, s->vc_base,s->vc_bytes)) return true;
        /* New guest writes between failed attempts are committed only after
         * the previous target has been acknowledged, preserving retry CAS. */
    }
}

bool ps2_tpak_init(const char *directory, Ps2TpakLog log) {
    if (!directory || slots[0].connected || slots[1].connected || !path_copy(root_directory, directory)) return false;
    memset(slots, 0, sizeof slots); memset(&stats, 0, sizeof stats); logger = log;
    migrate_saves();
    char config[PATH_BYTES];
    if (!path_join(config, directory, "transferpak.cfg")) return false;
    FILE *f = fopen(config, "r");
    if (!f) {
        bool missing = errno == ENOENT;
        message(missing ? "TPAK: sin configuracion; ningun accesorio" : "TPAK: no se puede leer configuracion");
        return missing;
    }
    char line[PATH_BYTES+64], roms[SLOTS][PATH_BYTES] = {{0}}, saves[SLOTS][PATH_BYTES] = {{0}};
    bool enabled[SLOTS] = {true, true}, ok = true;
    uint64_t titles[SLOTS] = {0}; bool vc[SLOTS] = {false}; bool writeback = false;
    while (fgets(line, sizeof line, f)) {
        if (!strchr(line, '\n') && !feof(f)) { ok = false; break; }
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        unsigned i = !strncmp(line, "pak2_", 5) ? 1 : 0;
        char *key = line + (i ? 5 : 0), *value = strchr(key, '=');
        if (!value) { ok = false; break; }
        *value++ = 0;
        /* pak2_: el Transfer Pak del mando 2 (P2) del modo de un jugador. En
         * red cada consola pone uno solo; el menú pide quitar el otro. */
        if (!strcmp(key, "writeback") && i == 0) {
            if (strcmp(value, "0") && strcmp(value, "1")) ok = false;
            else writeback = value[0] == '1';
        } else if (!strcmp(key, "connected")) {
            if (strcmp(value, "0") && strcmp(value, "1")) ok = false;
            else enabled[i] = value[0] == '1';
        } else if (!strcmp(key, "rom")) ok &= path_join(roms[i], directory, value);
        else if (!strcmp(key, "save")) {
            if (!strncmp(value, "vc ", 3)) {
                vc[i] = true;
                char id[17], name[40], extra;
                if (sscanf(value+3, "%16s %39s %c", id, name, &extra) != 2 || strlen(id) != 16 || strcmp(name, "sav.dat")) ok = false;
                else {
                    for (unsigned j = 0; j < 16; ++j) if (!isxdigit((unsigned char)id[j])) ok = false;
                    if (ok) titles[i] = strtoull(id, NULL, 16);
                }
            }
            else {
                vc[i] = false;
                char given[PATH_BYTES];
                ok &= path_join(given, directory, !strncmp(value, "sd ", 3) ? value+3 : value) && saves_path(given, saves[i]);
            }
        }
        /* Other Stadium 1 menu preferences do not configure the SD backend. */
    }
    if (ferror(f)) ok = false;
    if (fclose(f)) ok = false;
    if (!ok) { message("TPAK: configuracion invalida; ningun accesorio conectado"); return false; }
    for (unsigned i = 0; i < SLOTS; ++i) if (enabled[i] && roms[i][0]) {
        if (vc[i]) { if (!connect_vc(i, roms[i], titles[i], writeback)) ok = false; continue; }
        if (!saves[i][0] && !ps2_tpak_sd_save_path(roms[i], saves[i], sizeof saves[i])) { ok = false; continue; }
        if (!ps2_tpak_connect(i, roms[i], saves[i])) ok = false;
    }
    return ok;
}
uint8_t ps2_tpak_pattern(void) {
    return (uint8_t)((slots[0].connected ? 1 : 0) | (slots[1].connected ? 2 : 0));
}
int32_t ps2_tpak_status(int channel) {
    return channel >= 0 && channel < SLOTS && slots[channel].connected ? 0 : 1;
}
static bool unsupported_vc_clock(Slot *s, uint16_t block) {
    /* RTC reads and latch commands are supported. Reject actual register
     * writes until conversion back to VC is implemented and verified. */
    if (!s->vc || !gen2(s->info.game) || !s->pak.enabled || s->pak.bank != 2 ||
        block < (0xe000 >> 5) || !s->cart.ram_enabled ||
        s->cart.ram_bank < 8 || s->cart.ram_bank > 12) return false;
    if (!s->vc_clock_warned) message("TPAK: escritura RTC de GSC VC no admitida en esta etapa");
    s->vc_clock_warned = true; return true;
}
int32_t ps2_tpak_read(int channel, uint16_t block, uint8_t out[32]) {
    if (ps2_tpak_status(channel)) return 1;
    if (!out || block >= 0x800) return 5;
    Slot *s = &slots[channel];
    if (s->cart.rtc_present) psr_gbcart_rtc_advance(&s->cart, wall_seconds());
    /* Una vez por conexión: con P1 y P2, el registro dice que el juego ve cada uno. */
    if (!s->read_logged) { s->read_logged = true; message("TPAK %d: el juego lee el Pak (%s)", channel+1, s->info.title); }
    ++stats.reads; psr_tpak_read_block(&s->pak, block, out); return 0;
}
int32_t ps2_tpak_write(int channel, uint16_t block, const uint8_t in[32]) {
    if (ps2_tpak_status(channel)) return 1;
    if (!in || block >= 0x800) return 5;
    Slot *s = &slots[channel];
    if (unsupported_vc_clock(s, block)) return 5;
    if (s->cart.rtc_present) psr_gbcart_rtc_advance(&s->cart, wall_seconds());
    ++stats.writes;
    uint32_t before = s->cart.stat_writes;
    psr_tpak_write_block(&s->pak, block, in);
    stats.ram_writes += s->cart.stat_writes - before;
    if (s->cart.stat_writes != before && (s->cart.ram_dirty || s->cart.rtc_dirty)) { s->pending = true; s->warned = false; }
    return 0;
}
void (*ps2_tpak_lock_hook)(bool lock);
static void guard(bool lock) { if (ps2_tpak_lock_hook) ps2_tpak_lock_hook(lock); }
bool ps2_tpak_rtc_now(unsigned index, uint8_t out[5]) {
    if (index >= SLOTS || !out) return false;
    Slot *s = &slots[index];
    guard(true);
    bool ok = s->connected && s->cart.rtc_present;
    if (ok) { psr_gbcart_rtc_advance(&s->cart, wall_seconds()); memcpy(out, s->cart.rtc_live, 5); }
    guard(false);
    return ok;
}
bool ps2_tpak_cart(unsigned index, const uint8_t **rom, uint32_t *rom_bytes, const uint8_t **ram, uint32_t *ram_bytes) {
    if (index >= SLOTS || !slots[index].connected || !slots[index].rom || !slots[index].ram) return false;
    Slot *s = &slots[index];
    *rom = s->rom; *rom_bytes = (uint32_t)s->cart.rom_size;
    *ram = s->ram; *ram_bytes = (uint32_t)s->cart.ram_size;
    return true;
}
bool ps2_tpak_cart_store(unsigned index, const uint8_t *ram, uint32_t bytes, const uint8_t rtc[5]) {
    if (index >= SLOTS || !slots[index].connected || !slots[index].ram || bytes != slots[index].cart.ram_size) return false;
    Slot *s = &slots[index];
    guard(true);
    if (memcmp(s->ram, ram, bytes)) { memcpy(s->ram, ram, bytes); s->cart.ram_dirty = true; }
    if (rtc && s->cart.rtc_present) {
        memcpy(s->cart.rtc_live, rtc, 5); s->cart.rtc_time = wall_seconds(); s->cart.rtc_dirty = true;
    }
    s->pending = true;
    guard(false);
    return true;
}
/* The guest's cartridge state is copied under the save lock; the slow file and
 * VC writes then run on that copy without holding it (see ps2_saves.h). */
static bool flush_slot(unsigned i, uint64_t now_ms, bool force) {
    Slot *s = &slots[i];
    guard(true);
    if (!s->connected || (!s->cart.ram_dirty && !s->cart.rtc_dirty)) { guard(false); return true; }
    if (s->borrowed) { s->cart.ram_dirty = s->cart.rtc_dirty = false; s->pending = false; guard(false); return true; }
    if (s->pending) { s->last_change = now_ms; s->pending = false; }
    if (!force && now_ms - s->last_change < FLUSH_MS) { guard(false); return true; }
    if (!cartridge_save_valid(&s->info, s->ram)) {
        guard(false);
        if (!s->warned) message("TPAK %u: partida incompleta; se conserva el archivo anterior", i+1);
        s->warned = true; return false;
    }
    uint8_t tail[48];
    if (s->rtc_bytes) {
        psr_gbcart_rtc_advance(&s->cart, wall_seconds());
        psr_gbcart_rtc_save(&s->cart, tail);
    }
    size_t bytes = s->vc ? s->vc_bytes : SAVE_BYTES;
    uint8_t *copy = malloc(bytes);
    if (copy) memcpy(copy, s->ram, bytes);
    uint32_t writes = s->cart.stat_writes;
    guard(false);
    if (!copy || !(s->vc ? flush_vc(s, i, copy) : commit_image(s->save_path, copy, tail, s->rtc_bytes))) {
        free(copy);
        if (!s->warned) save_event(i, PS2_TPAK_SAVE_FAILED);
        if (!s->warned) message("TPAK %u: error de escritura; se conserva copia anterior; reintento pendiente", i+1);
        s->warned = true; s->last_change = now_ms; return false;
    }
    free(copy);
    guard(true);
    /* Writes during the file commit stay dirty for the next flush. */
    if (s->cart.stat_writes == writes) { s->cart.ram_dirty = false; s->cart.rtc_dirty = false; }
    guard(false);
    s->warned = false; ++stats.saves;
    if (!s->vc) save_event(i, PS2_TPAK_SAVED_SD);
    message("TPAK %u: partida guardada (%s); anterior en .bak", i+1, s->save_path);
    return true;
}
bool ps2_tpak_dirty(void) {
    for (unsigned i = 0; i < SLOTS; ++i)
        if (slots[i].connected && !slots[i].borrowed && (slots[i].cart.ram_dirty || slots[i].cart.rtc_dirty)) return true;
    return false;
}
bool ps2_tpak_flush(uint64_t now_ms, bool force) {
    bool ok = true;
    for (unsigned i = 0; i < SLOTS; ++i) if (!flush_slot(i, now_ms, force)) ok = false;
    return ok;
}
bool ps2_tpak_shutdown(void) {
    if (!ps2_tpak_flush(0, true)) return false;
    for (unsigned i = 0; i < SLOTS; ++i) discard_slot(i);
    return true;
}
Ps2TpakStats ps2_tpak_stats(void) { return stats; }
bool ps2_tpak_connect_vc(unsigned index, const char *rom_path, uint64_t title, bool writeback) {
    return rom_path && connect_vc(index, rom_path, title, writeback);
}
bool ps2_tpak_borrow(unsigned index, const uint8_t *rom, uint32_t rom_bytes, const uint8_t ram[0x8000],
                     bool has_rtc, const uint8_t rtc[5], uint64_t at, void *owner, void (*owner_free)(void *)) {
    if (index >= SLOTS || !rom || !ram || !ps2_tpak_disconnect(index)) return false;
    PsrGbInfo info;
    if (!psr_gb_identify(rom, rom_bytes, &info) || info.rom_size != rom_bytes || info.ram_size != SAVE_BYTES ||
        (info.mbc != PSR_MBC3 && info.mbc != PSR_MBC5)) {
        message("TPAK %u: cartucho del otro jugador no valido", index+1); return false;
    }
    uint8_t *copy = malloc(SAVE_BYTES);
    if (!copy) return false;
    memcpy(copy, ram, SAVE_BYTES);
    guard(true);
    Slot *s = &slots[index];
    memset(s, 0, sizeof *s);
    s->info = info; s->rom = (uint8_t *)rom; s->ram = copy;
    s->borrowed = true; s->owner = owner; s->owner_free = owner_free;
    psr_gbcart_init(&s->cart, rom, rom_bytes, copy, SAVE_BYTES, info.mbc);
    if (has_rtc && rtc) {
        s->cart.rtc_present = true;
        memcpy(s->cart.rtc_live, rtc, 5); memcpy(s->cart.rtc_latched, rtc, 5); s->cart.rtc_time = at;
    }
    psr_tpak_reset(&s->pak, &s->cart);
    s->connected = true;
    guard(false);
    message("TPAK %u: cartucho del otro jugador (%s, ROM %u bytes; no se guarda)", index+1, info.title, (unsigned)rom_bytes);
    return true;
}
bool ps2_tpak_move(unsigned from, unsigned to) {
    if (from >= SLOTS || to >= SLOTS || from == to) return false;
    if (!ps2_tpak_disconnect(to)) return false;
    if (!slots[from].connected) return true;
    if (!flush_slot(from, 0, true)) return false;
    guard(true);
    slots[to] = slots[from];
    memset(&slots[from], 0, sizeof slots[from]);
    Slot *s = &slots[to];
    s->cart.ram = s->ram;
    psr_tpak_reset(&s->pak, &s->cart);
    guard(false);
    message("TPAK: el cartucho del Pak %u pasa al Pak %u", from+1, to+1);
    return true;
}
bool ps2_tpak_session(unsigned index, bool has_rtc, const uint8_t rtc[5], uint64_t at) {
    if (index >= SLOTS || !slots[index].connected) return false;
    guard(true);
    Slot *s = &slots[index];
    const bool rtc_present = s->cart.rtc_present;
    psr_gbcart_init(&s->cart, s->rom, s->cart.rom_size, s->ram, SAVE_BYTES, s->info.mbc);
    if (rtc_present || has_rtc) {
        s->cart.rtc_present = true;
        if (rtc) { memcpy(s->cart.rtc_live, rtc, 5); memcpy(s->cart.rtc_latched, rtc, 5); }
        s->cart.rtc_time = at;
    }
    s->cart.ram_dirty = s->pending;
    psr_tpak_reset(&s->pak, &s->cart);
    guard(false);
    return true;
}
bool ps2_tpak_reload(unsigned index) {
    if (index >= SLOTS || !slots[index].connected || slots[index].borrowed) return false;
    Slot *s = &slots[index];
    char rom[PATH_BYTES], save[PATH_BYTES];
    const bool vc = s->vc, writeback = s->writeback;
    const uint64_t title = s->title;
    strcpy(rom, s->rom_path); strcpy(save, s->save_path);
    guard(true);
    discard_slot(index);
    const bool ok = vc ? connect_vc(index, rom, title, writeback) : connect_image(index, rom, save, NULL);
    guard(false);
    message("TPAK %u: cartucho recargado desde su partida, sin guardar lo pendiente%s", index+1, ok ? "" : " (FALLO)");
    return ok;
}
bool ps2_tpak_disconnect(unsigned index) {
    if (index >= SLOTS) return false;
    if (!slots[index].connected) return true;
    if (!flush_slot(index, 0, true)) return false;
    guard(true);
    discard_slot(index);
    guard(false);
    message("TPAK %u: cartucho retirado", index+1);
    return true;
}
/* The player's name and ID: RBY at 0x2598/0x2605, GSC at 0x200B/0x2009,
 * in the games' own character set (0x50 ends the name). */
void ps2_tpak_trainer(int game, const uint8_t *ram, char name_out[12], unsigned *id_out) {
    const bool second = gen2((PsrGbGame)game);
    const uint8_t *name = ram + (second ? 0x200b : 0x2598), *id = ram + (second ? 0x2009 : 0x2605);
    size_t k = 0;
    for (unsigned i = 0; i < 11 && k + 1 < 12; ++i) {
        const uint8_t c = name[i];
        if (c == 0x50) break;
        name_out[k++] = c >= 0x80 && c <= 0x99 ? (char)('A' + c - 0x80)
                      : c >= 0xa0 && c <= 0xb9 ? (char)('a' + c - 0xa0)
                      : c >= 0xf6 ? (char)('0' + c - 0xf6) : c == 0x7f ? ' ' : '?';
    }
    name_out[k] = 0;
    *id_out = (unsigned)id[0] << 8 | id[1];
}
void ps2_tpak_info(unsigned index, Ps2TpakInfo *out) {
    memset(out, 0, sizeof *out);
    if (index >= SLOTS) return;
    guard(true);
    const Slot *s = &slots[index];
    if (s->connected) {
        out->connected = true; out->vc = s->vc; out->writeback = s->writeback;
        out->game = (int)s->info.game; out->title = s->title;
        strcpy(out->rom_path, s->rom_path); strcpy(out->save_path, s->save_path);
        ps2_tpak_trainer((int)s->info.game, s->ram, out->trainer, &out->trainer_id);
        out->female = s->info.game == PSR_GB_CRYSTAL && s->ram[PS2_CRYSTAL_GENDER] == 1;
    }
    guard(false);
}
