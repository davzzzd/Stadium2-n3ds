/* Despacho de funciones del juego completo: sección residente y fragmentos
 * reubicados por el cargador original (func_800046F8). */
#include "recomp.h"
#include "funcs.h"
#include "librecomp/sections.h"
#include "recomp_overlays.inl"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>
#ifdef PS2_NATIVE_BATTLE
#ifdef __3DS__
#include <3ds.h>
#else
#include <chrono>
#endif
#endif

extern "C" {
#include "ps2full.h"
#ifdef PS2_NATIVE_BATTLE
#include "native_battle.h"
#include "native_benchmark.h"
#include "native_control.h"
#include "../native/native_scene.h"
#include "../native/native_transform_state.h"
#include "../native/native_actor_root.h"
#include "../native/native_camera.h"
#include "../native/native_render.h"
#include "../native/native_material.h"
#include "../native/native_lighting.h"
#include "../native/native_model_effect.h"
#include "../native/native_effect_surface.h"
#include "../native/native_particle.h"
#include "../native/native_effect_model.h"
#endif
}
#ifdef PS2_NATIVE_BATTLE
/* Console profile: exclusive time per adapter entry point (nested adapters are
 * subtracted from their callers). Game thread only; read by the periodic log. */
struct NativeProfileSlot{const char *name;uint64_t ticks,calls;};
static NativeProfileSlot native_profile_slots[192];static unsigned native_profile_count;
static bool native_profile_enabled; /* "profile" line in native-off.txt; off by default */
static uint64_t native_profile_child[64];static unsigned native_profile_depth;
static inline uint64_t native_profile_now(){
#ifdef __3DS__
    return svcGetSystemTick();
#else
    return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}
static NativeProfileSlot *native_profile_register(const char *name){
    if(native_profile_count==sizeof(native_profile_slots)/sizeof(*native_profile_slots))return &native_profile_slots[0];
    native_profile_slots[native_profile_count]={name,0,0};return &native_profile_slots[native_profile_count++];
}
#ifdef PS2_GAME_PROF
/* The game-thread sampler (main_3ds.c) sees each adapter as 0xC0000000 | slot
 * instead of whichever recompiled function ran last. */
extern "C" volatile uint32_t ps2_prof_pc;
extern "C" const char *ps2_native_profile_name(uint32_t pc){
    unsigned i=pc&0xffffu;return (pc&0xffff0000u)==0xC0000000u&&i<native_profile_count?native_profile_slots[i].name:nullptr;}
static uint32_t native_prof_current;
#define NATIVE_PROF_REMARK() (ps2_prof_pc=native_prof_current)
#else
#define NATIVE_PROF_REMARK() ((void)0)
#endif
class NativeProfileScope{
    NativeProfileSlot *slot;uint64_t start;unsigned depth;
#ifdef PS2_GAME_PROF
    uint32_t prev_pc,prev_current;
#endif
public:
    explicit NativeProfileScope(NativeProfileSlot *s):slot(native_profile_enabled?s:nullptr),start(0),depth(native_profile_depth){
#ifdef PS2_GAME_PROF
        prev_pc=ps2_prof_pc;prev_current=native_prof_current;
        native_prof_current=0xC0000000u|(uint32_t)(s-native_profile_slots);ps2_prof_pc=native_prof_current;
#endif
        if(!slot)return;start=native_profile_now();if(depth<64)native_profile_child[depth]=0;++native_profile_depth;}
    ~NativeProfileScope(){
#ifdef PS2_GAME_PROF
        native_prof_current=prev_current;ps2_prof_pc=prev_pc;
#endif
        if(!slot)return;
        uint64_t t=native_profile_now()-start,child=depth<64?native_profile_child[depth]:0;--native_profile_depth;
        slot->ticks+=t>child?t-child:0;slot->calls++;if(depth&&depth-1<64)native_profile_child[depth-1]+=t;}
    NativeProfileScope(const NativeProfileScope&)=delete;
    NativeProfileScope& operator=(const NativeProfileScope&)=delete;
};
#define NATIVE_PROFILE_SCOPE(name) static NativeProfileSlot *native_profile_slot_=native_profile_register(name);     NativeProfileScope native_profile_scope_(native_profile_slot_)
/* Top entries since the previous report, as milliseconds per second of play. */
extern "C" void ps2_native_profile_report(void (*out)(const char *fmt,...),double seconds,double tick_hz){
    if(!out||seconds<=0||!native_profile_enabled)return;
    unsigned order[192];unsigned n=native_profile_count;for(unsigned i=0;i<n;i++)order[i]=i;
    std::sort(order,order+n,[](unsigned a,unsigned b){return native_profile_slots[a].ticks>native_profile_slots[b].ticks;});
    double total=0;for(unsigned i=0;i<n;i++)total+=native_profile_slots[i].ticks;
    char line[1024];int len=std::snprintf(line,sizeof line,"perfil C (%.1f s): total %.1f ms/s",seconds,total/tick_hz*1000.0/seconds);
    for(unsigned i=0;i<n&&i<15;i++){const auto &e=native_profile_slots[order[i]];if(!e.ticks)break;
        if(len>=0&&(size_t)len<sizeof line)len+=std::snprintf(line+len,sizeof line-len," | %s %.2f ms/s %.0f/s",e.name,e.ticks/tick_hz*1000.0/seconds,e.calls/seconds);}
    out("%s\n",line);
    for(unsigned i=0;i<n;i++)native_profile_slots[i].ticks=native_profile_slots[i].calls=0;
}
#else
#define NATIVE_PROFILE_SCOPE(name) do{}while(0)
#endif

namespace {
struct Entry { uint32_t vram; recomp_func_t *func; };
struct Loaded { uint32_t base, size; size_t section; };

std::vector<Entry> resident;
std::vector<Loaded> loaded;
int32_t addresses[num_sections];
constexpr size_t RESIDENT_SECTION = 5;

/* Módulos descomprimidos de la ranura 0x8FF00000: comparten enlace y se
 * distinguen por el FNV-1a 64 de su cuerpo [0, relocOffset). */
struct ModuleHash { size_t index; uint64_t hash; };
const ModuleHash module_hashes[] = {
#include "fragment_hashes.inc"
};

uint8_t ram_byte(const uint8_t *ram, uint32_t address) { return ram[(address & 0x7fffffu) ^ 3u]; }

SectionTableEntry *section_by_index(size_t index) {
    for (auto &s : section_table) if (s.index == index) return &s;
    return nullptr;
}
recomp_func_t *find_in_section(const SectionTableEntry &s, uint32_t offset) {
    for (size_t i = 0; i < s.num_funcs; i++) if (s.funcs[i].offset == offset) return s.funcs[i].func;
    return nullptr;
}

/* Caché de destinos en fragmentos: el intérprete del GB Tower salta por
 * LOOKUP_FUNC en cada instrucción. Se vacía (epoch) en cada carga; un acierto
 * repite el efecto de la búsqueda sobre addresses[]. */
struct CachedTarget { uint32_t address, epoch, base; size_t section; recomp_func_t *func; };
CachedTarget target_cache[1024];
uint32_t target_epoch = 1;
size_t resolved_section; uint32_t resolved_base;
void diag(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void diag(const char *fmt, ...) {
    char line[200];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    /* En la 3DS stderr es la consola de la pantalla inferior: dibujar y
     * desplazar cada línea costaba ~3 ms al hilo del juego, y al entrar en un
     * modo se registran decenas de cargas (tirón y corte de audio). Allí va
     * solo al registro de la SD, que escribe otro hilo. */
#ifdef __3DS__
    if (!ps2full_diag_log)
#endif
    std::fprintf(stderr, "[ps2full] %s\n", line);
    if (ps2full_diag_log) ps2full_diag_log(line);
}

/* `jr $ra` + `nop`: no toca registros ni memoria. */
void empty_fragment_function(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
recomp_func_t *lookup_fragment(uint32_t a) {
    for (auto &l : loaded) {
        if (a - l.base >= l.size) continue;
        SectionTableEntry *s = section_by_index(l.section);
        /* El código recompilado calcula sus direcciones con section_addresses:
         * al entrar en una copia, sus reubicaciones apuntan a esa copia. */
        addresses[l.section] = (int32_t)l.base;
        if (recomp_func_t *f = find_in_section(*s, a - l.base)) {
            resolved_section = l.section; resolved_base = l.base;
            return f;
        }
        /* La cabecera del fragmento empieza con `j funcion` (ya reubicado). */
        uint32_t w = *(uint32_t *)(ps2full_ram() + (a & 0x7ffffcu));
        if ((w >> 26) == 2) {
            uint32_t target = (a & 0xf0000000u) | ((w & 0x3ffffffu) << 2);
            if (target != a) return lookup_fragment(target);
        }
        /* Una función vacía (`jr $ra` + `nop`) que el juego solo llama por
         * puntero: el análisis estático la funde con la anterior, sin entrada
         * propia. Un ataque en combate llamaba a la de 0x8412DE90 (sección
         * 242) y el juego se detenía. Se ejecuta como lo que es: nada. */
        const uint32_t w0 = *(uint32_t *)(ps2full_ram() + (a & 0x7ffffcu)),
                       w1 = *(uint32_t *)(ps2full_ram() + ((a + 4u) & 0x7ffffcu));
        if (!(a & 3u) && w0 == 0x03e00008u && w1 == 0u) {
            static uint32_t noted[16]; static unsigned nnoted;
            bool seen = false;
            for (unsigned i = 0; i < nnoted; i++) seen |= noted[i] == a;
            if (!seen && nnoted < 16u) { noted[nnoted++] = a; diag("funcion vacia por puntero: %08X (seccion %u)", a, (unsigned)l.section); }
            return empty_fragment_function;
        }
        /* Dos copias de una sección a la vez (la 83 en el laboratorio) y las
         * reubicaciones siguen a la última cargada; si el juego ya la liberó y
         * reutilizó esa memoria, un puntero calculado con su base cae en datos.
         * En la Pokédex, 0x80201300 (tabla de saltos de la 83, desplazamiento
         * 0x40) ya no tenía su `j` y el juego se detenía. Si otra copia de la
         * sección, con su cabecera, tiene el salto en el mismo sitio, esa es
         * la viva: la llamada va allí y las reubicaciones pasan a ella. */
        const uint32_t off = a - l.base;
        uint8_t *const ram = ps2full_ram();
        auto word = [&](uint32_t at) { return *(uint32_t *)(ram + (at & 0x7ffffcu)); };
        for (auto &o : loaded) {
            if (&o == &l || o.section != l.section || off >= o.size) continue;
            if (word(o.base + 8u) != 0x46524147u || word(o.base + 12u) != 0x4d454e54u) continue;
            if ((word(o.base + off) >> 26) != 2) continue;
            const uint32_t dead = l.base, live = o.base, section = (uint32_t)l.section;
            static unsigned notes;
            if (notes++ < 16u) diag("seccion %u: la copia en %08X ya no tiene codigo en %08X; se usa la de %08X",
                                    (unsigned)section, dead, a, live);
            loaded.erase(std::find_if(loaded.begin(), loaded.end(), [&](const Loaded &x) { return x.base == dead && x.section == section; }));
            target_epoch++;
            addresses[section] = (int32_t)live;
            return lookup_fragment(live + off);
        }
        ps2full_log_loaded();
        ps2full_fail("Funcion de fragmento desconocida", a);
    }
    /* Dirección de enlace de una sección cargada en otra base. El código
     * recompilado guarda el enlace de jal/jalr como constante de enlace (en la
     * N64 sería la dirección real), y el intérprete del GB Tower vuelve a su
     * bucle con `jr $v1` tras `jalr $v1, $ra`. La RDRAM acaba en 0x80800000,
     * así que estas direcciones no chocan con código cargado. Se usa la copia
     * a la que apuntan las reubicaciones de la sección. */
    if ((a & 0x1fffffffu) >= 0x00800000u) {
        const Loaded *hit = nullptr;
        for (auto &l : loaded) {
            SectionTableEntry *s = section_by_index(l.section);
            if (!s || a - s->ram_addr >= l.size || s->ram_addr == l.base) continue;
            if (!hit || (uint32_t)addresses[l.section] == l.base) hit = &l;
        }
        if (hit) return lookup_fragment(hit->base + (a - section_by_index(hit->section)->ram_addr));
    }
    ps2full_log_loaded();
    ps2full_fail("Destino fuera de codigo cargado", a);
    return nullptr;
}
}

extern "C" {
int32_t *section_addresses = addresses;
void (*ps2full_diag_log)(const char *line);
bool (*ps2full_low_memory)(size_t need);

bool ps2full_dispatch_init(void) {
#ifdef PS2_NATIVE_BATTLE
    ps2_native_transform_state_reset();
#endif
    resident.clear();
    loaded.clear();
    target_epoch++;
    for (auto &s : section_table) if (s.index < num_sections) addresses[s.index] = (int32_t)s.ram_addr;
    SectionTableEntry *text = section_by_index(RESIDENT_SECTION);
    if (!text || text->ram_addr != 0x80000400u) return false;
    for (size_t i = 0; i < text->num_funcs; i++)
        resident.push_back({text->ram_addr + text->funcs[i].offset, text->funcs[i].func});
    std::sort(resident.begin(), resident.end(), [](const Entry &a, const Entry &b) { return a.vram < b.vram; });
    return !resident.empty();
}

/* El fragmento recién copiado conserva en su primera palabra un `j` a su
 * dirección de enlace; esa base identifica la sección del ELF. */
static uint64_t frag_residency_ticks;   /* func_80002200: medida de la última carga */
void ps2full_fragment_loaded(uint8_t *ram, uint32_t base) {
    uint32_t word = *(uint32_t *)(ram + (base & 0x7fffffu));
    uint32_t magic0 = *(uint32_t *)(ram + ((base + 8) & 0x7fffffu));
    uint32_t magic1 = *(uint32_t *)(ram + ((base + 12) & 0x7fffffu));
    if ((word >> 26) != 2 || magic0 != 0x46524147u || magic1 != 0x4d454e54u) ps2full_fail("Cabecera de fragmento", base);
    uint32_t link = (0x80000000u | ((word & 0x3ffffffu) << 2)) & 0xfff00000u;
    SectionTableEntry *found = nullptr;
    uint64_t source_hash=0;
    for (auto &s : section_table) if (s.ram_addr == link && s.relocs) found = &s;
    if (!found) {
        /* Antes de reubicar, los bytes son los del envoltorio descomprimido. */
        uint32_t size = *(uint32_t *)(ram + ((base + 0x14) & 0x7fffffu));
        uint64_t hash = 0xcbf29ce484222325ull;
        /* El mismo FNV-1a por bytes, leyendo palabras: los fragmentos de enlace
         * compartido (0x8FF00000, varios al entrar en un modo) costaban unos
         * 10 ms cada uno en la 3DS byte a byte. */
        uint32_t i = 0;
        if (!(base & 3u))
            for (; i + 4u <= size; i += 4u) {
                const uint32_t w = *(const uint32_t *)(ram + ((base + i) & 0x7ffffcu));
                hash = (hash ^ (w >> 24)) * 0x100000001b3ull;
                hash = (hash ^ ((w >> 16) & 0xffu)) * 0x100000001b3ull;
                hash = (hash ^ ((w >> 8) & 0xffu)) * 0x100000001b3ull;
                hash = (hash ^ (w & 0xffu)) * 0x100000001b3ull;
            }
        for (; i < size; i++) hash = (hash ^ ram_byte(ram, base + i)) * 0x100000001b3ull;
        source_hash=hash;
        for (auto &m : module_hashes) if (m.hash == hash) found = section_by_index(m.index);
        if (!found || found->size != size) {
            std::fprintf(stderr, "[ps2full] modulo enlace %08X tamano %X hash %016llX\n", link, size, (unsigned long long)hash);
            ps2full_fail("Fragmento sin seccion", link);
        }
    }
    /* El código ocupa [0, relocOffset): el cargador puede colocar el siguiente
     * fragmento sobre la tabla de reubicación y la BSS de la sección ELF. */
    uint32_t extent = std::min(found->size, *(uint32_t *)(ram + ((base + 0x14) & 0x7fffffu)));
#ifdef PS2_NATIVE_BATTLE
    const uint64_t n0 = ps2full_ticks ? ps2full_ticks() : 0;
    ps2_native_source_invalidate(base,extent);
    ps2_native_residency_module(base,extent,source_hash);
    frag_residency_ticks = ps2full_ticks ? ps2full_ticks() - n0 : 0;
#endif
    /* Un mismo módulo puede estar cargado varias veces a la vez (el minijuego
     * de Pichu carga cuatro copias de la sección 411): solo se retira lo que
     * se solapa con la copia nueva. */
    std::vector<Loaded> gone;
    loaded.erase(std::remove_if(loaded.begin(), loaded.end(), [&](const Loaded &l) {
        bool overlaps = l.base < base + extent && base < l.base + l.size;
        if (overlaps) gone.push_back(l);
        return overlaps;
    }), loaded.end());
    loaded.push_back({base, extent, found->index});
    target_epoch++;
    addresses[found->index] = (int32_t)base;
    /* Las reubicaciones de una sección siguen la última copia en la que se
     * entró; si esa copia se acaba de pisar, pasan a la copia superviviente
     * más reciente. Si no, un puntero calculado con la base vieja (p. ej. los
     * callbacks de mezcla de 0x81501C9C) cae dentro del fragmento nuevo. */
    for (const Loaded &g : gone) {
        diag("fragmento seccion %u en %08X pisado", (unsigned)g.section, g.base);
        if ((uint32_t)addresses[g.section] != g.base) continue;
        auto alive = std::find_if(loaded.rbegin(), loaded.rend(), [&](const Loaded &l) { return l.section == g.section; });
        if (alive == loaded.rend()) continue;
        diag("seccion %u: base de reubicacion %08X -> %08X", (unsigned)g.section, g.base, alive->base);
        addresses[g.section] = (int32_t)alive->base;
    }
    ps2full_count_fragment(base, (uint32_t)found->index);
    diag("fragmento seccion %u enlace %08X en %08X (%X bytes)", (unsigned)found->index, link, base, extent);
}

void ps2full_log_loaded(void) {
    for (auto &l : loaded)
        diag("  cargado: seccion %u en %08X..%08X, reubicaciones con base %08X", (unsigned)l.section,
             l.base, l.base + l.size, (uint32_t)addresses[l.section]);
    diag("  ra %08X", ps2full_current_ra());
}

unsigned ps2full_loaded_sections(uint32_t *out, unsigned max) {
    unsigned n = 0;
    for (auto &l : loaded) if (n < max) out[n++] = (uint32_t)l.section;
    std::sort(out, out + n);
    return n;
}

uint32_t ps2full_fragment_section(uint32_t address) {
    for (auto &l : loaded) if (address - l.base < l.size) return (uint32_t)l.section;
    return 0;
}

uint32_t ps2full_section_base(uint32_t section) {
    for (auto &l : loaded) if (l.section == section) return l.base;
    return 0;
}

recomp_func_t *get_function(int32_t vram) {
    uint32_t a = (uint32_t)vram;
    if (a >= 0x80000400u && a < 0x800a95e0u) {
        auto it = std::lower_bound(resident.begin(), resident.end(), a, [](const Entry &e, uint32_t v) { return e.vram < v; });
        if (it != resident.end() && it->vram == a) return it->func;
        ps2full_fail("Funcion residente desconocida", a);
    }
    CachedTarget &c = target_cache[(a >> 2) & 1023u];
    if (c.address == a && c.epoch == target_epoch) {
        addresses[c.section] = (int32_t)c.base;
        return c.func;
    }
    recomp_func_t *f = lookup_fragment(a);
    c = {a, target_epoch, resolved_base, resolved_section, f};
    return f;
}


/* Reubicación de fragmentos en C nativo: el mismo código MIPS de
 * func_80002200 (y de sus hojas 0x80002460, 0x80002490 y _bzero) con los
 * registros en variables locales en vez de en ctx. Mismas lecturas y
 * escrituras de RDRAM y de la pila del juego, mismos checkpoints del
 * planificador en los mismos saltos atrás, y los mismos registros al volver.
 * Las operaciones de caché (0x8007DAC0, 0x8007DA10, 0x80078F90) son HLE vacías
 * en runtime.c; si dejaran de serlo habría que llamarlas aquí.
 * Ver port/docs/REUBICACION_FRAGMENTOS.md. */
static void reloc_native(uint8_t *rdram, recomp_context *ctx) {
    gpr r1 = ctx->r1, r2 = ctx->r2, r3 = ctx->r3, r4 = ctx->r4, r5 = ctx->r5, r6 = ctx->r6, r7 = ctx->r7;
    gpr r8 = ctx->r8, r9 = ctx->r9, r10 = ctx->r10, r11 = ctx->r11, r12 = ctx->r12, r13 = ctx->r13;
    gpr r14 = ctx->r14, r15 = ctx->r15, r24 = ctx->r24, r25 = ctx->r25;
    gpr r16, r17, r18, r19, r20, r21, r22, r23, r30;
    const gpr sp = ADD32(ctx->r29, -0X180);
    ctx->r29 = sp;
    MEM_W(0X3C, sp) = ctx->r31;
    MEM_W(0X38, sp) = ctx->r30;
    MEM_W(0X34, sp) = ctx->r23;
    MEM_W(0X30, sp) = ctx->r22;
    MEM_W(0X2C, sp) = ctx->r21;
    MEM_W(0X28, sp) = ctx->r20;
    MEM_W(0X24, sp) = ctx->r19;
    MEM_W(0X20, sp) = ctx->r18;
    MEM_W(0X1C, sp) = ctx->r17;
    MEM_W(0X18, sp) = ctx->r16;
    /* 0x80002490: dirección enlazada (0x81000000..0x8FFFFFFF, 1 MiB por
     * segmento) a dirección cargada según la tabla de 0x800CDD90. */
    /* (Macro y no lambda: la lambda no se integraba y llevaba todos los
     * registros a memoria.) */
#define RELOC_TRANSLATE() do {                                          r1 = r4 < S32(0X8100U << 16) ? 1 : 0;                           if (r1 != 0) r1 = S32(0X9000U << 16);                           else {                                                              r1 = S32(0X9000U << 16);                                        r1 = r4 < r1 ? 1 : 0;                                           r6 = S32(0X800DU << 16);                                        if (r1 != 0) {                                                      r1 = S32(0XFF0U << 16);                                         r3 = r4 & r1;                                                   r3 = S32(U32(r3) >> 20);                                        r3 = ADD32(r3, -0X10);                                          r6 = ADD32(r6, -0X39D0);                                        r14 = S32(r3 << 3);                                             r15 = ADD32(r6, r14);                                           r24 = MEM_W(0X0, r15);                                          r1 = S32(0XFU << 16);                                           r1 = r1 | 0XFFFF;                                               r5 = r4 & r1;                                                   if (r24 != 0) {                                                     r25 = S32(r3 << 3);                                             r8 = ADD32(r6, r25);                                            r9 = MEM_W(0X0, r8);                                            r4 = ADD32(r9, r5);                                         }                                                           }                                                           }                                                               r2 = r4;                                                    } while (0)
    r2 = MEM_W(0X14, ctx->r5);
    r3 = MEM_W(0X1C, ctx->r5);
    r16 = ctx->r4;
    r20 = ctx->r5;
    r19 = ADD32(r2, ctx->r5);
    r14 = SUB32(r3, r2);
    MEM_W(0X70, sp) = r14;
    /* osInvalICache(base, tamaño) y osInvalDCache(base, tamaño): vacías. */
    r5 = MEM_W(0X1C, r20);
    /* 0x80002460(id, base, tamaño): entrada id de la tabla de segmentos. */
    r4 = r16;
    r6 = MEM_W(0X1C, r20);
    r15 = S32(0X800DU << 16);
    r15 = ADD32(r15, -0X39D0);
    r14 = S32(r4 << 3);
    r2 = ADD32(r14, r15);
    MEM_W(0X0, r2) = r20;
    MEM_W(0X4, r2) = r6;
    r5 = r20;
    r4 = MEM_W(0X0, r19);
    r22 = 0;
    r21 = r19;
    r23 = ADD32(sp, 0XFC);
    r18 = ctx->r18;
    r30 = ctx->r30;
    r17 = ctx->r17;
    if (r4 != 0) {
        r18 = S32(0XFFU << 16) | 0XFFFF;
        r30 = ADD32(sp, 0X7C);
        for (;;) {
            r5 = MEM_W(0X4, r21);
            r1 = S32(0X7F00U << 16);
            r2 = S32(U32(r5 & r1) >> 24);
            r1 = 2;
            r15 = r5 & r18;
            if (r2 == r1) {
                /* 2: palabra de 32 bits. */
                r16 = ADD32(r15, r20);
                r4 = MEM_W(0X0, r16);
                RELOC_TRANSLATE();
                MEM_W(0X0, r16) = r2;
                r4 = MEM_W(0X0, r19);
                r22 = ADD32(r22, 0X1);
            } else {
                r1 = 4;
                r24 = r5 & r18;
                if (r2 == r1) {
                    /* 4: destino de 26 bits de j/jal. */
                    r16 = ADD32(r24, r20);
                    r4 = MEM_W(0X0, r16);
                    r1 = S32(0XFFFU << 16) | 0XFFFC;
                    r4 = S32(r4 << 2);
                    r4 = r4 & r1;
                    r1 = S32(0X8000U << 16);
                    r4 = ADD32(r4, r1);
                    RELOC_TRANSLATE();
                    r25 = MEM_W(0X0, r16);
                    r1 = S32(0XFC00U << 16);
                    r8 = r25 & r1;
                    r1 = S32(0XFFFU << 16) | 0XFFFF;
                    r9 = r2 & r1;
                    r10 = S32(U32(r9) >> 2);
                    r11 = r8 | r10;
                    MEM_W(0X0, r16) = r11;
                    r4 = MEM_W(0X0, r19);
                    r22 = ADD32(r22, 0X1);
                } else {
                    r1 = 5;
                    r12 = r5 & r18;
                    if (r2 == r1) {
                        /* 5: lui (HI16); se guarda su dirección y su palabra por rt. */
                        r16 = ADD32(r12, r20);
                        r13 = MEM_W(0X0, r16);
                        r14 = S32(U32(r13) >> 16);
                        r15 = r14 & 0X1F;
                        r24 = S32(r15 << 2);
                        r25 = ADD32(r23, r24);
                        MEM_W(0X0, r25) = r16;
                        r2 = MEM_W(0X0, r16);
                        r9 = S32(U32(r2) >> 16);
                        r8 = r9 & 0X1F;
                        r10 = S32(r8 << 2);
                        r11 = ADD32(r30, r10);
                        MEM_W(0X0, r11) = r2;
                        r4 = MEM_W(0X0, r19);
                        r22 = ADD32(r22, 0X1);
                    } else {
                        r1 = 6;
                        r12 = r5 & r18;
                        if (r2 == r1) {
                            /* 6: LO16 sobre rs; corrige también el lui guardado. */
                            r16 = ADD32(r12, r20);
                            r2 = MEM_W(0X0, r16);
                            r3 = S32(U32(r2) >> 21);
                            r3 = r3 & 0X1F;
                            r3 = S32(r3 << 2);
                            r6 = ADD32(r30, r3);
                            r24 = MEM_W(0X0, r6);
                            r14 = S32(r2 << 16);
                            r13 = ADD32(r23, r3);
                            r15 = S32(SIGNED(r14) >> 16);
                            r25 = S32(r24 << 16);
                            r17 = MEM_W(0X0, r13);
                            r4 = ADD32(r15, r25);
                            RELOC_TRANSLATE();
                            r9 = r2 & 0X8000;
                            r5 = S32(0XFFFFU << 16);
                            r3 = r9 != 0 ? 1 : 0;
                            r8 = MEM_W(0X0, r17);
                            r11 = S32(U32(r2) >> 16);
                            r12 = ADD32(r11, r3);
                            r10 = r8 & r5;
                            r13 = r10 | r12;
                            MEM_W(0X0, r17) = r13;
                            r14 = MEM_W(0X0, r16);
                            r15 = r2 & 0XFFFF;
                            r24 = r14 & r5;
                            r25 = r24 | r15;
                            MEM_W(0X0, r16) = r25;
                            r4 = MEM_W(0X0, r19);
                        }
                        r22 = ADD32(r22, 0X1);
                    }
                }
            }
            r1 = r22 < r4 ? 1 : 0;
            r21 = ADD32(r21, 0X4);
            if (r1 == 0) break;
            ultramodern_scheduler_tick_vram(0x80002404u);
        }
    }
    r5 = MEM_W(0X70, sp);
    if (r5 != 0) {
        /* _bzero(base + [0x14], [0x1C] - [0x14]): el .bss pisa la tabla. */
        r9 = MEM_W(0X14, r20);
        r4 = ADD32(r9, r20);
        r1 = SIGNED(r5) < 0XC ? 1 : 0;
        r3 = SUB32(0, r4);
        if (r1 == 0) {
            r3 = r3 & 0X3;
            r5 = SUB32(r5, r3);
            if (r3 != 0) {
                do_swl(rdram, 0X0, r4, 0);
                r4 = ADD32(r4, r3);
            }
            r1 = ADD32(0, -0X20);
            r7 = r5 & r1;
            r5 = SUB32(r5, r7);
            if (r7 != 0) {
                r7 = ADD32(r7, r4);
                for (;;) {
                    r4 = ADD32(r4, 0X20);
                    uint32_t *w = (uint32_t *)ps2_mem(rdram, (uint32_t)(r4 - 0X20), 4);
                    if ((uint32_t)((r4 - 0X20) & 0x1fffffffu) <= PS2_RDRAM_BYTES - 0x20u) {
                        w[0] = w[1] = w[2] = w[3] = w[4] = w[5] = w[6] = w[7] = 0;
                    } else {
                        for (int k = 0; k < 8; k++) MEM_W(-0X20 + 4 * k, r4) = 0;
                    }
                    if (r4 == r7) break;
                    ultramodern_scheduler_tick_vram(0x80076F64u);
                }
            }
            r1 = ADD32(0, -0X4);
            r7 = r5 & r1;
            r5 = SUB32(r5, r7);
            if (r7 != 0) {
                r7 = ADD32(r7, r4);
                for (;;) {
                    r4 = ADD32(r4, 0X4);
                    MEM_W(-0X4, r4) = 0;
                    if (r4 == r7) break;
                    ultramodern_scheduler_tick_vram(0x80076F84u);
                }
            }
        }
        if (SIGNED(r5) > 0) {
            r5 = ADD32(r5, r4);
            for (;;) {
                r4 = ADD32(r4, 0X1);
                MEM_B(-0X1, r4) = 0;
                if (r4 == r5) break;
                ultramodern_scheduler_tick_vram(0x80076F9Cu);
            }
        }
    }
    /* osWritebackDCache(base, tamaño): vacía. */
    r4 = r20;
    r5 = MEM_W(0X1C, r20);
    ctx->r1 = r1; ctx->r2 = r2; ctx->r3 = r3; ctx->r4 = r4; ctx->r5 = r5; ctx->r6 = r6; ctx->r7 = r7;
    ctx->r8 = r8; ctx->r9 = r9; ctx->r10 = r10; ctx->r11 = r11; ctx->r12 = r12; ctx->r13 = r13;
    ctx->r14 = r14; ctx->r15 = r15; ctx->r24 = r24; ctx->r25 = r25;
    (void)r17; (void)r18; (void)r21; (void)r22; (void)r23; (void)r30;
    ctx->r31 = MEM_W(0X3C, sp);
    ctx->r16 = MEM_W(0X18, sp);
    ctx->r17 = MEM_W(0X1C, sp);
    ctx->r18 = MEM_W(0X20, sp);
    ctx->r19 = MEM_W(0X24, sp);
    ctx->r20 = MEM_W(0X28, sp);
    ctx->r21 = MEM_W(0X2C, sp);
    ctx->r22 = MEM_W(0X30, sp);
    ctx->r23 = MEM_W(0X34, sp);
    ctx->r30 = MEM_W(0X38, sp);
    ctx->r29 = ADD32(sp, 0X180);
    /* jr $ra, igual que el código generado. */
    uint32_t target = U32(ctx->r31);
    {
        uint32_t section_base = (uint32_t)section_addresses[5];
        uint32_t section_offset = target - section_base;
        if (section_base != 0x80000400u && section_offset < 0x000A7A80u) target = 0x80000400u + section_offset;
    }
    if (target != ctx->host_return_target) recomp_request_tailcall(ctx, (gpr)(int32_t)target);
#undef RELOC_TRANSLATE
}

/* PS2FULL_RELOC (PC): "orig" usa la reubicación recompilada; el resto, la
 * nativa. PS2FULL_RELOC_LOG=fichero anota tras cada carga un hash de toda la
 * RDRAM y de los registros, y el tiempo acumulado, para comparar dos
 * ejecuciones deterministas (port/tools/reloc_compare.py). */
static int reloc_mode = -1;
#ifndef __3DS__
extern "C" int ps2full_no_ticks;
#endif
static FILE *reloc_log;
static uint64_t reloc_hash_bytes(uint64_t h, const void *p, size_t n) {
    const uint64_t *w = (const uint64_t *)p;
    for (size_t i = 0; i < n / 8; i++) h = (h ^ w[i]) * 0x100000001b3ull;
    return h;
}

/* Envoltura de la reubicación original de fragmentos (ver prepare_full.py):
 * func_80002200(id, base) la usan el cargador de módulos y el de archivos. */
void func_80002200_original(uint8_t *rdram, recomp_context *ctx);
void func_80002200(uint8_t *rdram, recomp_context *ctx) {
    /* Cargas de más de 2 ms al registro (los tirones al entrar en un modo):
     * registro del port, residencia de modelos nativos y reubicación original. */
    const uint64_t t0 = ps2full_ticks ? ps2full_ticks() : 0;
    const uint32_t base = (uint32_t)ctx->r5;
    frag_residency_ticks = 0;
    ps2full_fragment_loaded(rdram, base);
    const uint64_t t1 = ps2full_ticks ? ps2full_ticks() : 0;
    if (reloc_mode < 0) {
        reloc_mode = 1;
#ifndef __3DS__
        const char *mode = getenv("PS2FULL_RELOC");
        if (mode && !strcmp(mode, "orig")) reloc_mode = 0;
        const char *log = getenv("PS2FULL_RELOC_LOG");
        if (log) reloc_log = fopen(log, "w");
#endif
    }
    const uint32_t id = (uint32_t)ctx->r4;
    const uint32_t entries = reloc_log ? *(uint32_t *)(rdram + ((base + *(uint32_t *)(rdram + ((base + 0x14) & 0x7fffffu))) & 0x7fffffu)) : 0;
    const uint32_t bss = reloc_log ? *(uint32_t *)(rdram + ((base + 0x1c) & 0x7fffffu)) - *(uint32_t *)(rdram + ((base + 0x14) & 0x7fffffu)) : 0;
#ifndef __3DS__
    /* Con el registro: banco de las dos versiones sobre copias de la RDRAM, sin
     * checkpoints (el tiempo de reloj de la carga real incluye otros hilos). */
    double bench_us[2] = {0, 0};
    bool bench_same = true;
    if (reloc_log && ps2full_ticks) {
        static std::vector<uint8_t> copy[2];
        recomp_context out[2];
        for (int m = 0; m < 2; m++) {
            copy[m].resize(PS2_RDRAM_BYTES);
            uint64_t best = ~0ull;
            /* Tras la primera copia entera sólo se reponen el módulo, la pila
             * y la tabla de segmentos (lo que escribe): medida con caché caliente. */
            const uint32_t mod = base & 0x7fffffu, size = *(uint32_t *)(rdram + ((base + 0x1c) & 0x7fffffu));
            const uint32_t stk = ((uint32_t)ctx->r29 - 0x180u) & 0x7fffffu;
            for (int rep = 0; rep < 5; rep++) {
                if (rep == 0 || mod + size > PS2_RDRAM_BYTES || stk + 0x180u > PS2_RDRAM_BYTES)
                    memcpy(copy[m].data(), rdram, PS2_RDRAM_BYTES);
                else {
                    memcpy(copy[m].data() + mod, rdram + mod, size);
                    memcpy(copy[m].data() + stk, rdram + stk, 0x180);
                    memcpy(copy[m].data() + 0xcc630u, rdram + 0xcc630u, 0x800);
                }
                out[m] = *ctx;
                ps2full_no_ticks = 1;
                const uint64_t b0 = ps2full_ticks();
                if (m) reloc_native(copy[m].data(), &out[m]);
                else func_80002200_original(copy[m].data(), &out[m]);
                const uint64_t b1 = ps2full_ticks();
                ps2full_no_ticks = 0;
                if (b1 - b0 < best) best = b1 - b0;
            }
            bench_us[m] = best / 1000.0;
        }
        bench_same = !memcmp(copy[0].data(), copy[1].data(), PS2_RDRAM_BYTES) && !memcmp(&out[0], &out[1], sizeof out[0]);
    }
#endif
    const uint64_t tr = ps2full_ticks ? ps2full_ticks() : 0;
    if (reloc_mode) reloc_native(rdram, ctx);
    else func_80002200_original(rdram, ctx);
    if (reloc_log) {
        static unsigned count;
        static uint64_t total;
        total += ps2full_ticks ? ps2full_ticks() - tr : 0;
        uint64_t h = reloc_hash_bytes(0xcbf29ce484222325ull, rdram, PS2_RDRAM_BYTES);
        gpr regs[32] = {0, ctx->r1, ctx->r2, ctx->r3, ctx->r4, ctx->r5, ctx->r6, ctx->r7, ctx->r8, ctx->r9, ctx->r10,
                        ctx->r11, ctx->r12, ctx->r13, ctx->r14, ctx->r15, ctx->r16, ctx->r17, ctx->r18, ctx->r19,
                        ctx->r20, ctx->r21, ctx->r22, ctx->r23, ctx->r24, ctx->r25, ctx->r26, ctx->r27, ctx->r28,
                        ctx->r29, ctx->r30, ctx->r31};
        fprintf(reloc_log, "%u id=%u base=%08X ram=%016llx regs=%016llx tail=%d n=%u t=%llu", count++, id, base,
                (unsigned long long)h, (unsigned long long)reloc_hash_bytes(0xcbf29ce484222325ull, regs, sizeof regs),
                ctx->tailcall_pending ? 1 : 0, entries, (unsigned long long)total);
        fprintf(reloc_log, " bss=%u", bss);
#ifndef __3DS__
        fprintf(reloc_log, " banco orig=%.1fus nat=%.1fus %s", bench_us[0], bench_us[1], bench_same ? "igual" : "DISTINTO");
#endif
        fputc('\n', reloc_log);
        fflush(reloc_log);
    }
    if (ps2full_ticks) {
#ifdef __3DS__
        const double per_ms = 268111.856;
#else
        const double per_ms = 1e6;
#endif
        const uint64_t t2 = ps2full_ticks();
        static unsigned logged;
        if ((t2 - t0) / per_ms > 2.0 && logged++ < 200)
            diag("fragmento lento en %08X: registro %.1f ms (residencia de modelos %.1f ms), reubicacion %.1f ms", base,
                 (t1 - t0) / per_ms, frag_residency_ticks / per_ms, (t2 - t1) / per_ms);
    }
}

#include "native_controller.inc"
void func_81003680_original(uint8_t*,recomp_context*);
void func_81003DAC_original(uint8_t*,recomp_context*);
void func_8003F44C_original(uint8_t*,recomp_context*);
void func_80071FD0_original(uint8_t*,recomp_context*);
void func_80072060_original(uint8_t*,recomp_context*);
void func_81003F44_original(uint8_t*,recomp_context*);
void func_810020E0_original(uint8_t*,recomp_context*);
void func_8003D9F0_original(uint8_t*,recomp_context*);
void func_810033DC_original(uint8_t*,recomp_context*);
void func_80072730_original(uint8_t*,recomp_context*);
void func_800725EC_original(uint8_t*,recomp_context*);
void func_800727DC_original(uint8_t*,recomp_context*);
void func_80072868_original(uint8_t*,recomp_context*);
void func_8007224C_original(uint8_t*,recomp_context*);
void func_81004818_original(uint8_t*,recomp_context*);
void func_81005524_original(uint8_t*,recomp_context*);
void func_800713C4_original(uint8_t*,recomp_context*);
void func_80070510_original(uint8_t*,recomp_context*);
void func_80070E58_original(uint8_t*,recomp_context*);
void func_8006FAF8_original(uint8_t*,recomp_context*);
void func_80070354_original(uint8_t*,recomp_context*);
void func_8006F9C8_original(uint8_t*,recomp_context*);
void func_8006F6BC_original(uint8_t*,recomp_context*);
void func_80070218_original(uint8_t*,recomp_context*);
void func_80070A3C_original(uint8_t*,recomp_context*);
void func_80070C38_original(uint8_t*,recomp_context*);
void func_80070D48_original(uint8_t*,recomp_context*);
void func_80070F20_original(uint8_t*,recomp_context*);
void func_8007103C_original(uint8_t*,recomp_context*);
void func_800711B0_original(uint8_t*,recomp_context*);
void func_80071780_original(uint8_t*,recomp_context*);
void func_80071E5C_original(uint8_t*,recomp_context*);
void func_81005AC0_original(uint8_t*,recomp_context*);
void func_81005F80_original(uint8_t*,recomp_context*);
void func_810039CC_original(uint8_t*,recomp_context*);
void func_81003A74_original(uint8_t*,recomp_context*);
void func_81003B78_original(uint8_t*,recomp_context*);
void func_81003C30_original(uint8_t*,recomp_context*);
void func_81003CC0_original(uint8_t*,recomp_context*);
void func_81005DB4_original(uint8_t*,recomp_context*);
void func_81005F38_original(uint8_t*,recomp_context*);
void func_8003A1C8_original(uint8_t*,recomp_context*);
void func_8003A270_original(uint8_t*,recomp_context*);
void func_8003B250_original(uint8_t*,recomp_context*);
void func_8003D920_original(uint8_t*,recomp_context*);
void func_8003D788_original(uint8_t*,recomp_context*);
void func_80036E0C_original(uint8_t*,recomp_context*);
void func_8003E7C8_original(uint8_t*,recomp_context*);
void func_800364B8_original(uint8_t*,recomp_context*);
void func_80036330_original(uint8_t*,recomp_context*);
void func_80036938_original(uint8_t*,recomp_context*);
void func_80036B6C_original(uint8_t*,recomp_context*);
void func_80039104_original(uint8_t*,recomp_context*);
void func_8003B5D8_original(uint8_t*,recomp_context*);
void func_8003B500_original(uint8_t*,recomp_context*);
void func_8003B590_original(uint8_t*,recomp_context*);
void func_8003B8F0_original(uint8_t*,recomp_context*);
void func_800391B8_original(uint8_t*,recomp_context*);
void func_8003BBB4_original(uint8_t*,recomp_context*);
void func_8003BB48_original(uint8_t*,recomp_context*);
void func_8003BF80_original(uint8_t*,recomp_context*);
void func_8003B38C_original(uint8_t*,recomp_context*);
void func_8003A3CC_original(uint8_t*,recomp_context*);
void func_8003A04C_original(uint8_t*,recomp_context*);
void func_80006FB0_original(uint8_t*,recomp_context*);
void func_8003936C_original(uint8_t*,recomp_context*);
void func_80007364_original(uint8_t*,recomp_context*);
void func_8000758C_original(uint8_t*,recomp_context*);
void func_8003AA68_original(uint8_t*,recomp_context*);
void func_8003AAFC_original(uint8_t*,recomp_context*);
void func_80039600_original(uint8_t*,recomp_context*);
void func_800397F8_original(uint8_t*,recomp_context*);
void func_80039C20_original(uint8_t*,recomp_context*);
void func_8003CC84_original(uint8_t*,recomp_context*);
void func_8003DA38_original(uint8_t*,recomp_context*);
void func_8003DC2C_original(uint8_t*,recomp_context*);
void func_8003C00C_original(uint8_t*,recomp_context*);
void func_8003C290_original(uint8_t*,recomp_context*);
void func_8003C8B8_original(uint8_t*,recomp_context*);
void func_8003A6F4_original(uint8_t*,recomp_context*);
void func_80038F70_original(uint8_t*,recomp_context*);
void func_800392C0_original(uint8_t*,recomp_context*);
void func_8003A860_original(uint8_t*,recomp_context*);
void func_8003A8CC_original(uint8_t*,recomp_context*);
void func_8003A958_original(uint8_t*,recomp_context*);
void func_8003ACA4_original(uint8_t*,recomp_context*);
void func_8003AF44_original(uint8_t*,recomp_context*);
void func_8003B118_original(uint8_t*,recomp_context*);
void func_8003AB8C_original(uint8_t*,recomp_context*);
void func_8003A340_original(uint8_t*,recomp_context*);
void func_8003A6CC_original(uint8_t*,recomp_context*);
void func_8003C270_original(uint8_t*,recomp_context*);
void func_8003B434_original(uint8_t*,recomp_context*);
void func_8003B4AC_original(uint8_t*,recomp_context*);
void func_8003BDF0_original(uint8_t*,recomp_context*);
void func_8003BE9C_original(uint8_t*,recomp_context*);
void func_8003C1D8_original(uint8_t*,recomp_context*);
void func_8003C244_original(uint8_t*,recomp_context*);
void func_8003AB84_original(uint8_t*,recomp_context*);
void func_8003AF3C_original(uint8_t*,recomp_context*);
#ifdef PS2_NATIVE_BATTLE
static bool native_actor;
static unsigned native_skipped;
static unsigned native_matrices,native_restored,native_packed;
static unsigned native_channels,native_transforms;
static bool native_math_enabled;
static uint64_t native_ticks() {
#ifdef __3DS__
    return svcGetSystemTick();
#else
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}
static uint64_t native_frequency() {
#ifdef __3DS__
    return SYSCLOCK_ARM11;
#else
    return 1000000000;
#endif
}
static uint32_t native_module,native_packet_address;
static uint32_t native_last_matrix,native_last_matrix_cache;
static uint32_t native_matrix_caches[16];
static unsigned native_matrix_cache_count;
static Ps2NativePosePacket native_packet;
static Ps2NativeActorCapture native_actor_capture;
static bool native_actor_capture_ready;
static bool native_source_actor,native_source_valid;
static uint32_t native_source_module,native_source_patches[NATIVE_SOURCE_MAX_DRAWS];
static unsigned native_source_draws;
/* Console counters: source-bound actors admitted, drawn natively, and returned to the original draws. */
static uint64_t native_source_admitted,native_source_native,native_source_original;
extern "C" unsigned long long psr_native_source_counts[3];
static uint32_t native_word(uint8_t *r,uint32_t a) {return *(uint32_t*)(r+(a&0x7ffffc));}
static void native_write(uint8_t *r,uint32_t a,uint32_t v) {*(uint32_t*)(r+(a&0x7ffffc))=v;}
static bool native_calculate(uint8_t *r,recomp_context *ctx,unsigned kind) {
    if(kind==PS2_NATIVE_BENCH_CHANNELS) {
        if((int32_t)ctx->r7<0||(int32_t)ctx->r7>51||ctx->r7%3)return false;
        ps2_native_benchmark_capture(r,kind,(uint32_t)ctx->r4,(uint32_t)ctx->r5,(uint32_t)ctx->r6,(int32_t)ctx->r7);
        return ps2_native_battle_channels(r,(uint32_t)ctx->r4,(uint32_t)ctx->r5,(uint32_t)ctx->r6,(int32_t)ctx->r7,native_packet.base.actor);
    }
    ps2_native_benchmark_capture(r,kind,(uint32_t)ctx->r5,(uint32_t)ctx->r6,(uint32_t)ctx->r7,0);
    return ps2_native_battle_transform(r,kind,(uint32_t)ctx->r4,(uint32_t)ctx->r5,(uint32_t)ctx->r6,(uint32_t)ctx->r7);
}
static bool native_benchmark_run(uint8_t *r,unsigned kind,int channel,bool original,uint64_t *elapsed) {
    recomp_context c={};c.r4=(int32_t)PS2_BENCH_OUT;c.r5=(int32_t)PS2_BENCH_A;
    c.r6=(int32_t)PS2_BENCH_B;c.r7=(int32_t)PS2_BENCH_SCALE;c.r29=(int32_t)PS2_BENCH_STACK;
    if(kind==PS2_NATIVE_BENCH_CHANNELS){c.r5=(int32_t)(PS2_BENCH_OUT+32);c.r6=(int32_t)(PS2_BENCH_OUT+64);c.r7=channel;}
    bool ok=true;
    /* Prevent context setup from sinking into the timed original branch. */
    asm volatile("" : : "g"(&c) : "memory");
    uint64_t start=native_ticks();
    if(original) {
        switch(kind) {
        case PS2_NATIVE_ROTATE:func_800364B8_original(r,&c);break;
        case PS2_NATIVE_CONCAT:func_80036938_original(r,&c);break;
        case PS2_NATIVE_SCALE:func_80036B6C_original(r,&c);break;
        case PS2_NATIVE_LOCAL:func_80036330_original(r,&c);break;
        case PS2_NATIVE_BENCH_CHANNELS:func_8003E7C8_original(r,&c);break;
        default:ok=false;
        }
    } else if(kind==PS2_NATIVE_BENCH_CHANNELS)
        ok=ps2_native_battle_channels(r,PS2_BENCH_OUT,PS2_BENCH_OUT+32,PS2_BENCH_OUT+64,channel,PS2_BENCH_ACTOR);
    else ok=ps2_native_battle_transform(r,kind,PS2_BENCH_OUT,PS2_BENCH_A,PS2_BENCH_B,PS2_BENCH_SCALE);
    asm volatile("" ::: "memory");
    *elapsed=native_ticks()-start;
    return ok&&c.r29==(gpr)(int32_t)PS2_BENCH_STACK&&!c.tailcall_pending;
}
#include "native_state.inc"
#include "native_graph.inc"
#include "native_transform.inc"
#include "native_frontend.inc"
#include "native_camera.inc"
#include "native_render.inc"
#include "native_material.inc"
#include "native_scene_render.inc"
#include "native_lighting.inc"
#include "native_model_effect.inc"
#include "native_effect_surface.inc"
#include "native_particle.inc"
#include "native_effect_model.inc"
void ps2_native_graphics_trace(FILE *file){
    if(!file)return;
    uint64_t handlers=0,lights=0,clears=0,effects=0;
    for(auto n:native_scene_render_calls)handlers+=n;
    for(auto n:native_lighting_calls)lights+=n;
    for(auto n:native_model_effect_calls)effects+=n;
    for(auto n:native_render_clears)clears+=n;
    std::fprintf(file,"graphics_c cumulative: scene_walks=%llu scene_roots=%llu scene_handler_calls=%llu scene_alternatives=%llu material_draws=%llu bindings=%llu resets=%llu submissions=%llu pass_begin=%llu pass_end=%llu material_alternatives=%llu closures=%llu scissors=%llu fades=%llu wipes=%llu clears=%llu render_alternatives=%llu light_fog=%llu lighting_alternatives=%llu state_pool_misses=%llu root_alternatives=%llu camera_alternatives=%llu frontend_alternatives=%llu transform_alternatives=%llu encoder_alternatives=%llu model_effects=%llu effect_alternatives=%llu surface_effects=%llu surface_alternatives=%llu particle_matrices=%llu particle_matrix_alternatives=%llu particle_materials=%llu particle_material_alternatives=%llu particle_draws=%llu particle_draw_alternatives=%llu particle_frames=%llu particle_frame_alternatives=%llu effect_model_vertices=%llu effect_model_geometry=%llu effect_model_alternatives=%llu flame_frames=%llu flame_alternatives=%llu effect_motion=%llu effect_motion_alternatives=%llu effect_constraints=%llu effect_constraint_alternatives=%llu effect_initial=%llu effect_initial_alternatives=%llu effect_prepares=%llu effect_prepare_alternatives=%llu effect_initializations=%llu effect_initialization_alternatives=%llu effect_update_transforms=%llu effect_update_transform_alternatives=%llu effect_normals=%llu effect_normal_alternatives=%llu\n",
        (unsigned long long)native_scene_lists,(unsigned long long)native_scene_roots,(unsigned long long)handlers,(unsigned long long)native_scene_render_fallbacks,
        (unsigned long long)native_material_draws,(unsigned long long)native_material_bindings,(unsigned long long)native_material_resets,(unsigned long long)native_material_submissions,
        (unsigned long long)native_material_pass_begins,(unsigned long long)native_material_pass_ends,(unsigned long long)native_material_fallbacks,
        (unsigned long long)native_render_closures,(unsigned long long)native_render_scissors,(unsigned long long)native_render_fades,(unsigned long long)native_render_wipes,
        (unsigned long long)clears,(unsigned long long)native_render_fallbacks,(unsigned long long)lights,(unsigned long long)native_lighting_fallbacks,(unsigned long long)native_state_pool_misses,
        (unsigned long long)native_scene_root_fallbacks,(unsigned long long)native_camera_fallbacks,(unsigned long long)native_frontend_fallbacks,
        (unsigned long long)native_general_fallbacks,(unsigned long long)native_general_encoder_legacy,
        (unsigned long long)effects,(unsigned long long)native_model_effect_fallbacks,
        (unsigned long long)native_effect_surface_calls,(unsigned long long)native_effect_surface_fallbacks,
        (unsigned long long)(native_particle_matrix_calls[0]+native_particle_matrix_calls[1]+native_particle_matrix_calls[2]+native_particle_matrix_calls[3]),(unsigned long long)native_particle_matrix_fallbacks,(unsigned long long)native_particle_material_calls,(unsigned long long)native_particle_material_fallbacks,(unsigned long long)native_particle_draw_calls,(unsigned long long)native_particle_draw_fallbacks,(unsigned long long)native_particle_frame_calls,(unsigned long long)native_particle_frame_fallbacks,(unsigned long long)native_effect_model_calls[0],(unsigned long long)native_effect_model_calls[1],(unsigned long long)native_effect_model_fallbacks,(unsigned long long)native_effect_flame_calls,(unsigned long long)native_effect_flame_fallbacks,(unsigned long long)(native_effect_motion_calls[0]+native_effect_motion_calls[1]+native_effect_motion_calls[2]+native_effect_motion_calls[3]),(unsigned long long)native_effect_motion_fallbacks,(unsigned long long)(native_effect_constraint_calls[0]+native_effect_constraint_calls[1]),(unsigned long long)native_effect_constraint_fallbacks,(unsigned long long)(native_effect_initial_calls[0]+native_effect_initial_calls[1]),(unsigned long long)native_effect_initial_fallbacks,(unsigned long long)native_effect_prepare_calls,(unsigned long long)native_effect_prepare_fallbacks,(unsigned long long)native_effect_initialize_calls,(unsigned long long)native_effect_initialize_fallbacks,(unsigned long long)(native_effect_update_transform_calls+native_effect_update_transform_alt_calls),(unsigned long long)native_effect_update_transform_fallbacks,(unsigned long long)native_effect_normals_calls,(unsigned long long)native_effect_normals_fallbacks);
    std::fprintf(file,"source_actors cumulative: admitted=%llu native=%llu original=%llu gpu_draws=%llu gpu_rejected=%llu live_texture_draws=%llu\n",
        (unsigned long long)native_source_admitted,(unsigned long long)native_source_native,(unsigned long long)native_source_original,
        psr_native_source_counts[0],psr_native_source_counts[1],psr_native_source_counts[2]);
    std::fprintf(file,"effect_engine_c cumulative: frames=%llu alternatives=%llu\n",
        (unsigned long long)native_effect_frame_calls,(unsigned long long)native_effect_frame_fallbacks);
}
#endif
#ifdef PS2_NATIVE_BATTLE
#define NATIVE_STATE_ORIGINAL(fn) native_state_original(r,ctx,fn)
#else
#define NATIVE_STATE_ORIGINAL(fn) fn(r,ctx)
#endif
void func_81003680(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,8))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81003680_original);
}
void func_81003DAC(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,9))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81003DAC_original);
}
void func_8003F44C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,10))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003F44C_original);
}
void func_80071FD0(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,11))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80071FD0_original);
}
void func_80072060(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,12))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80072060_original);
}
void func_81003F44(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,13))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81003F44_original);
}
void func_810020E0(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,14))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_810020E0_original);
}
void func_8003D9F0(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,15))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003D9F0_original);
}
void func_810033DC(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_effect_surface_callback(r,ctx))return;++native_effect_surface_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_810033DC_original);
}
void func_80072730(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_particle_enabled){if(native_particle_matrix(r,ctx,false))return;++native_particle_matrix_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80072730_original);
}
void func_800725EC(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_particle_enabled){if(native_particle_matrix(r,ctx,true))return;++native_particle_matrix_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_800725EC_original);
}
void func_800727DC(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_particle_enabled){if(native_particle_matrix(r,ctx,2))return;++native_particle_matrix_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_800727DC_original);
}
void func_80072868(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_particle_enabled){if(native_particle_matrix(r,ctx,3))return;++native_particle_matrix_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80072868_original);
}
void func_8007224C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_particle_enabled){if(native_particle_material_callback(r,ctx))return;++native_particle_material_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8007224C_original);
}
void func_81004818(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_particle_enabled){if(native_particle_draw_callback(r,ctx))return;++native_particle_draw_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81004818_original);
}
void func_81005524(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_particle_enabled){if(native_particle_frame_callback(r,ctx))return;++native_particle_frame_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81005524_original);
}
void func_800713C4(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_frame_callback(r,ctx))return;++native_effect_frame_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_800713C4_original);
}
void func_80070510(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_update_transform_callback(r,ctx,true))return;++native_effect_update_transform_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80070510_original);
}
void func_80070E58(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_motion_callback(r,ctx,3))return;++native_effect_motion_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80070E58_original);
}
void func_8006FAF8(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_normals_callback(r,ctx))return;++native_effect_normals_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8006FAF8_original);
}
void func_80070354(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_update_transform_callback(r,ctx))return;++native_effect_update_transform_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80070354_original);
}
void func_8006F9C8(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_initialize_callback(r,ctx))return;++native_effect_initialize_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8006F9C8_original);
}
void func_8006F6BC(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_prepare_callback(r,ctx))return;++native_effect_prepare_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8006F6BC_original);
}
void func_80070218(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_initial_transform_callback(r,ctx))return;++native_effect_initial_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80070218_original);
}
void func_80070A3C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_connections_callback(r,ctx))return;++native_effect_initial_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80070A3C_original);
}
void func_80070C38(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_constraint_callback(r,ctx,false))return;++native_effect_constraint_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80070C38_original);
}
void func_80070D48(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_constraint_callback(r,ctx,true))return;++native_effect_constraint_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80070D48_original);
}
void func_80070F20(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_motion_callback(r,ctx,0))return;++native_effect_motion_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80070F20_original);
}
void func_8007103C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_motion_callback(r,ctx,1))return;++native_effect_motion_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8007103C_original);
}
void func_800711B0(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_motion_callback(r,ctx,2))return;++native_effect_motion_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_800711B0_original);
}
void func_80071780(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_model_callback(r,ctx,false))return;++native_effect_model_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80071780_original);
}
void func_80071E5C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_model_callback(r,ctx,true))return;++native_effect_model_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80071E5C_original);
}
void func_81005AC0(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_effect_model_enabled){if(native_effect_flame_callback(r,ctx))return;++native_effect_flame_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81005AC0_original);
}
void func_81005F80(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,0))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81005F80_original);
}
void func_810039CC(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,1))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_810039CC_original);
}
void func_81003A74(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,2))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81003A74_original);
}
void func_81003B78(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,3))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81003B78_original);
}
void func_81003C30(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,4))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81003C30_original);
}
void func_81003CC0(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,5))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81003CC0_original);
}
void func_81005DB4(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,6))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81005DB4_original);
}
void func_81005F38(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_model_effect_enabled){if(native_model_effect_callback(r,ctx,7))return;++native_model_effect_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_81005F38_original);
}
void func_8003A1C8(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_source_actor) {
        native_state_capture(r,ctx,(uint32_t)ctx->r4,&native_actor_capture);
        if(native_scene_enabled&&native_scene_children(r,ctx,2))return;
        NATIVE_STATE_ORIGINAL(func_8003A1C8_original);return;
    }
    if(native_actor) {
        if(native_actor_capture_ready)ps2_native_actor_capture_joint(r,(uint32_t)ctx->r4,&native_actor_capture);
        ps2_native_battle_joint(r,(uint32_t)ctx->r4,native_module,&native_packet);
        if(native_graph_enabled){native_children(r,ctx);return;}
        NATIVE_STATE_ORIGINAL(func_8003A1C8_original);return;
    }
    if(!native_actor&&ps2_native_battle_capture(r,(uint32_t)ctx->r4,&native_packet.base,&native_module)) {
        native_packet.bone_mask=0;native_packet.bytes=sizeof(native_packet);
        recomp_context saved=*ctx;
        unsigned packet_bytes=(unsigned)ps2_native_battle_packet_bytes();
        native_actor_capture_ready=ps2_native_actor_capture_begin(r,&native_packet.base,native_module,&native_actor_capture);
        if(native_actor_capture_ready)packet_bytes=std::max(packet_bytes,(unsigned)ps2_native_actor_packet_bytes(native_actor_capture.model));
        ctx->r4=packet_bytes;func_80006D0C(r,ctx);NATIVE_PROF_REMARK();
        native_packet_address=(uint32_t)ctx->r2;*ctx=saved;
        if((native_packet_address&0xff800003u)==0x80000000u&&
           packet_bytes&&(native_packet_address&0x7fffff)<=0x800000-packet_bytes) {
            NativeStateForeign optimized_boundary(r,ctx);
            native_actor=true;native_skipped=native_matrices=native_restored=native_packed=0;
            native_channels=native_transforms=0;
            native_lists=native_nodes=native_callbacks=native_pushes=0;
            native_bones=native_bone_fallbacks=0;
            native_host_trs=native_guest_scratch=0;
            native_pose_bones=native_pose_legacy=native_pose_captures=0;
            native_clip_samples=native_clip_legacy=0;
            native_last_matrix=native_last_matrix_cache=0;
            native_matrix_cache_count=0;
            native_math_enabled=ps2_native_benchmark_begin(&native_packet.base);
            native_pose_ready=false;
            uint64_t start=native_ticks();
            if(native_graph_enabled)native_children(r,ctx);else NATIVE_STATE_ORIGINAL(func_8003A1C8_original);
            native_actor=false;
            uint64_t elapsed=native_ticks()-start;
            unsigned actor_us=(unsigned)(elapsed*1000000/native_frequency());
            for(unsigned i=0;i<native_matrix_cache_count;i++)native_write(r,native_matrix_caches[i],0);
            if(native_packet.bone_mask==PS2_NATIVE_ALL_BONES)native_packet.base.magic=PS2_NATIVE_SHARED_PACKET;
            /* The complete task is submitted only after this graph returns.
             * Keep the legacy evaluator as fallback for an incomplete pose. */
            bool typed_published=native_actor_capture_ready&&ps2_native_actor_capture_publish(r,&native_actor_capture,r+(native_packet_address&0x7fffff),packet_bytes);
            if(!typed_published&&!ps2_native_battle_publish(&native_packet,r+(native_packet_address&0x7fffff),packet_bytes))
                ps2full_fail("Native pose publication",native_packet_address);
            native_actor_capture_ready=false;
            ps2_native_benchmark_record(r,&native_packet,native_math_enabled,elapsed,native_frequency(),native_skipped,
                native_matrices>native_restored?native_matrices-native_restored:0,native_restored,native_packed,native_channels,native_transforms,native_benchmark_run);
            ps2_native_battle_trace(&native_packet,native_skipped,native_matrices,native_restored,native_packed,native_channels,native_transforms,actor_us,native_math_enabled,
                native_lists,native_nodes,native_callbacks,native_pushes,native_bones,native_bone_fallbacks,native_host_trs,native_guest_scratch,
                native_pose_bones,native_pose_legacy,native_pose_captures,native_clip_samples,native_clip_legacy);return;
        }
    }
    if(!native_actor&&ps2_native_source_capture_begin(r,(uint32_t)ctx->r4,&native_actor_capture)) {
        native_source_module=native_word(r,native_word(r,(uint32_t)ctx->r4+12)+44);
        native_source_actor=native_source_valid=true;native_source_draws=0;++native_source_admitted;
        if(!native_scene_enabled||!native_scene_children(r,ctx,2))NATIVE_STATE_ORIGINAL(func_8003A1C8_original);
        native_source_actor=false;
        const NativeSource *source=native_actor_capture.model->source;
        bool complete=native_source_valid&&native_source_draws==source->header->draws;
        for(unsigned i=0;i<native_source_draws&&complete;i++)
            complete=native_word(r,native_source_patches[i])==0xde000000u&&
                     native_word(r,native_source_patches[i]+4)==native_source_module+source->draws[i].dl;
        if(complete) {
            recomp_context saved=*ctx;unsigned bytes=(unsigned)ps2_native_actor_packet_bytes(native_actor_capture.model);
            ctx->r4=bytes;func_80006D0C(r,ctx);NATIVE_PROF_REMARK();uint32_t packet=(uint32_t)ctx->r2;*ctx=saved;
            if((packet&0xff800003u)==0x80000000u&&bytes&&(packet&0x7fffff)<=0x800000-bytes&&
               ps2_native_actor_capture_publish(r,&native_actor_capture,r+(packet&0x7fffff),bytes)) {
                /* Commit only after the complete pose and all original slots
                 * validate. Failure leaves every original draw untouched. */
                for(unsigned i=0;i<native_source_draws;i++) {
                    native_write(r,native_source_patches[i],PS2_NATIVE_SOURCE_COMMAND|i);
                    native_write(r,native_source_patches[i]+4,packet);
                }
                ++native_source_native;return;
            }
        }
        ++native_source_original;
        return;
    }
    if(native_scene_enabled&&native_scene_children(r,ctx,2))return;
#endif
    NATIVE_STATE_ORIGINAL(func_8003A1C8_original);
}
void func_8003A270(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_enabled&&native_scene_children(r,ctx,6))return;
#endif
    NATIVE_STATE_ORIGINAL(func_8003A270_original);
}
void func_8003B250(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_enabled) {
        if(native_scene_model(r,ctx))return;
        ++native_scene_root_fallbacks;
    }
#endif
    NATIVE_STATE_ORIGINAL(func_8003B250_original);
}
void func_80039104(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    if(native_actor&&native_graph_enabled&&native_push(r,ctx))return;
#endif
    func_80039104_original(r,ctx);
}
void func_8003B5D8(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_actor&&native_graph_enabled&&native_bones_enabled) {
        if(native_bone(r,ctx))return;
        ++native_bone_fallbacks;
    }
    if(!native_actor&&native_general_enabled) {
        if(native_general_bone(r,ctx,false))return;
        ++native_general_fallbacks;
    }
#endif
    NATIVE_STATE_ORIGINAL(func_8003B5D8_original);
}
void func_8003B500(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(!native_actor&&native_general_enabled) {
        if(native_general_scale(r,ctx,false))return;
        ++native_general_fallbacks;
    }
#endif
    NATIVE_STATE_ORIGINAL(func_8003B500_original);
}
void func_8003B590(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(!native_actor&&native_general_enabled) {
        if(native_general_scale(r,ctx,true))return;
        ++native_general_fallbacks;
    }
#endif
    NATIVE_STATE_ORIGINAL(func_8003B590_original);
}
void func_8003B8F0(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(!native_actor&&native_general_enabled) {
        if(native_general_bone(r,ctx,true))return;
        ++native_general_fallbacks;
    }
#endif
    NATIVE_STATE_ORIGINAL(func_8003B8F0_original);
}
void func_8003A340(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_reference(r,ctx))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003A340_original);
}
void func_8003A6CC(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_group(r,ctx,true))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003A6CC_original);
}
void func_8003C270(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_group(r,ctx,false))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003C270_original);
}
void func_8003B434(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_selector(r,ctx))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003B434_original);
}
void func_8003B4AC(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_matrix(r,ctx,0))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003B4AC_original);
}
void func_8003BDF0(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_matrix(r,ctx,1))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003BDF0_original);
}
void func_8003BE9C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_matrix(r,ctx,2))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003BE9C_original);
}
void func_8003C1D8(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_attachment(r,ctx))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003C1D8_original);
}
void func_8003C244(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_attachment_node(r,ctx))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003C244_original);
}
void func_8003AB84(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){++native_scene_render_calls[9];return;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003AB84_original);
}
void func_8003AF3C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){++native_scene_render_calls[10];return;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003AF3C_original);
}
void func_8003ACA4(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_lighting_enabled){if(native_lighting_node(r,ctx,0))return;++native_lighting_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003ACA4_original);
}
void func_8003AF44(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_lighting_enabled){if(native_lighting_node(r,ctx,1))return;++native_lighting_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003AF44_original);
}
void func_8003B118(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_lighting_enabled){if(native_lighting_node(r,ctx,2))return;++native_lighting_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003B118_original);
}
void func_8003AB8C(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_lighting_enabled){if(native_lighting_node(r,ctx,3))return;++native_lighting_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003AB8C_original);
}
void func_8003A6F4(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_view(r,ctx))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003A6F4_original);
}
void func_80038F70(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_initialize(r,ctx,false))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80038F70_original);
}
void func_800392C0(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_initialize(r,ctx,true))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_800392C0_original);
}
void func_8003A860(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_pass(r,ctx,0))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003A860_original);
}
void func_8003A8CC(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_pass(r,ctx,1))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003A8CC_original);
}
void func_8003A958(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_pass(r,ctx,2))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003A958_original);
}
void func_8003C290(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_effect_shadow(r,ctx))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003C290_original);
}
void func_8003C8B8(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_scene_render_enabled){if(native_scene_attachment_lookup(r,ctx))return;++native_scene_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003C8B8_original);
}
void func_8003C00C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_material_enabled){if(native_material_binding(r,ctx))return;++native_material_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003C00C_original);
}
void func_8003DA38(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_material_enabled){if(native_material_pass(r,ctx,false))return;++native_material_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003DA38_original);
}
void func_8003DC2C(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_material_enabled){if(native_material_pass(r,ctx,true))return;++native_material_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003DC2C_original);
}
void func_8003CC84(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_material_enabled){if(native_material_clear(r,ctx))return;++native_material_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003CC84_original);
}
void func_8003A04C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_render_enabled){if(native_render_close(r,ctx))return;++native_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003A04C_original);
}
void func_80006FB0(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_render_enabled){if(native_render_clip(r,ctx))return;++native_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80006FB0_original);
}
void func_80039600(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_render_enabled){if(native_render_shape(r,ctx,false))return;++native_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80039600_original);
}
void func_800397F8(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_render_enabled){if(native_render_wipe_vertices(r,ctx))return;++native_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_800397F8_original);
}
void func_80039C20(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_render_enabled){if(native_render_shape(r,ctx,true))return;++native_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80039C20_original);
}
void func_80007364(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_render_enabled){if(native_render_clear_call(r,ctx,false))return;++native_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_80007364_original);
}
void func_8000758C(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_render_enabled){if(native_render_clear_call(r,ctx,true))return;++native_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8000758C_original);
}
void func_8003AA68(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_render_enabled){if(native_render_clear_node(r,ctx,false))return;++native_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003AA68_original);
}
void func_8003AAFC(uint8_t*r,recomp_context*ctx){
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_render_enabled){if(native_render_clear_node(r,ctx,true))return;++native_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003AAFC_original);
}
void func_8003936C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(native_render_enabled){if(native_render_fade_vertices(r,ctx))return;++native_render_fallbacks;}
#endif
    NATIVE_STATE_ORIGINAL(func_8003936C_original);
}
void func_8003A3CC(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(!native_actor&&native_camera_enabled) {
        if(native_camera_node(r,ctx))return;
        ++native_camera_fallbacks;
    }
#endif
    NATIVE_STATE_ORIGINAL(func_8003A3CC_original);
}
void func_8003BBB4(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(!native_actor&&native_frontend_enabled) {
        if(native_frontend_actor(r,ctx))return;
        ++native_frontend_fallbacks;
    }
#endif
    NATIVE_STATE_ORIGINAL(func_8003BBB4_original);
}
void func_8003BB48(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(!native_actor&&native_frontend_enabled) {
        if(native_frontend_draw(r,ctx,true))return;
        ++native_frontend_fallbacks;
    }
#endif
    NATIVE_STATE_ORIGINAL(func_8003BB48_original);
}
void func_8003BF80(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(!native_actor&&native_frontend_enabled) {
        if(native_frontend_draw(r,ctx,false))return;
        ++native_frontend_fallbacks;
    }
#endif
    NATIVE_STATE_ORIGINAL(func_8003BF80_original);
}
void func_8003B38C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(!native_actor&&native_frontend_enabled) {
        if(native_frontend_depth(r,ctx))return;
        ++native_frontend_fallbacks;
    }
#endif
    NATIVE_STATE_ORIGINAL(func_8003B38C_original);
}
void func_800391B8(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    NATIVE_PROFILE_SCOPE(__func__);NativeStateScope state_scope(r,ctx);
    if(!native_actor&&native_general_enabled&&native_general_scale_push(r,ctx,(uint32_t)ctx->r4,(uint32_t)ctx->r5))return;
#endif
    NATIVE_STATE_ORIGINAL(func_800391B8_original);
}
void func_8003D920(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    if(native_source_actor) {
        uint32_t address=(uint32_t)ctx->r4,start=native_word(r,0x800d1c70);
        const NativeSource *source=native_actor_capture.model->source;
        bool known=native_source_draws<source->header->draws&&
                   address==native_source_module+source->draws[native_source_draws].dl;
        if(!known)for(unsigned i=0;i<source->header->draws;i++)known|=address==native_source_module+source->draws[i].dl;
        native_material_submit(r,ctx);
        if(known) {
            unsigned i=native_source_draws;
            if(i>=source->header->draws||address!=native_source_module+source->draws[i].dl||
               native_word(r,0x800d1c70)<start+8||native_word(r,start)!=0xde000000u||native_word(r,start+4)!=address)native_source_valid=false;
            else native_source_patches[native_source_draws++]=start;
        }
        return;
    }
    if(native_actor&&ps2_native_battle_geometry((uint32_t)ctx->r4,native_module)) {
        if(!native_word(r,0x80096280)||(native_word(r,0x801278a4)&2)||!r[0x1261b1^3]) {
            native_material_submit(r,ctx);return;
        }
        if(!native_skipped) {
            uint32_t dl=native_word(r,0x800d1c70);
            if((dl&0xff800007u)!=0x80000000u||(dl&0x7fffff)>0x7ffff8u)ps2full_fail("Native DL cursor",dl);
            native_write(r,dl,PS2_NATIVE_COMMAND);native_write(r,dl+4,native_packet_address);
            native_write(r,0x800d1c70,dl+8);
        }
        ++native_skipped;
        /* Preserve the original optional material reset without submitting DL. */
        ctx->r4=0;native_material_submit(r,ctx);return;
    }
    if(native_actor&&ctx->r4&&native_last_matrix&&native_word(r,0x80096280)&&!(native_word(r,0x801278a4)&2)&&r[0x1261b1^3]) {
        /* An unrecognized submission may need the suppressed matrix. Restore
         * it before following the original path, including its cache state. */
        uint32_t dl=native_word(r,0x800d1c70);
        native_write(r,dl,0xda380003u);native_write(r,dl+4,native_last_matrix&0x1fffffffu);
        native_write(r,0x800d1c70,dl+8);
        if(native_last_matrix_cache)native_write(r,native_last_matrix_cache,native_last_matrix);
        ++native_restored;
        native_last_matrix=native_last_matrix_cache=0;
    }
#endif
#ifdef PS2_NATIVE_BATTLE
    native_material_submit(r,ctx);
#else
    func_8003D920_original(r,ctx);
#endif
}
void func_80036E0C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    if(native_actor&&ps2_native_matrix_encode(r,(uint32_t)ctx->r4,(uint32_t)ctx->r5)) {++native_packed;return;}
#endif
    func_80036E0C_original(r,ctx);
}
void func_8003E7C8(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    bool actor_channel=native_actor&&native_math_enabled&&(int32_t)ctx->r7>=0&&(int32_t)ctx->r7<=51&&ctx->r7%3==0;
    if(native_controller_enabled&&actor_channel)
        ps2_native_benchmark_capture(r,PS2_NATIVE_BENCH_CHANNELS,(uint32_t)ctx->r4,(uint32_t)ctx->r5,(uint32_t)ctx->r6,(int32_t)ctx->r7);
    if(native_controller_enabled&&(!native_actor||native_math_enabled)&&
       ps2_native_body_read(r,(uint32_t)ctx->r4,(uint32_t)ctx->r5,(uint32_t)ctx->r6,(int32_t)ctx->r7)) {
        ++native_body_sample_calls;if(actor_channel)++native_channels;return;
    }
    ++native_body_sample_fallbacks;
#endif
    func_8003E7C8_original(r,ctx);
}
void func_800364B8(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    if(native_actor&&native_math_enabled&&native_calculate(r,ctx,PS2_NATIVE_ROTATE)) {++native_transforms;return;}
#endif
    func_800364B8_original(r,ctx);
}
void func_80036330(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    if(native_actor&&native_math_enabled&&native_calculate(r,ctx,PS2_NATIVE_LOCAL)) {++native_transforms;return;}
#endif
    func_80036330_original(r,ctx);
}
void func_80036938(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    if(native_actor&&native_math_enabled&&native_calculate(r,ctx,PS2_NATIVE_CONCAT)) {++native_transforms;return;}
#endif
    func_80036938_original(r,ctx);
}
void func_80036B6C(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    if(native_actor&&native_math_enabled&&native_calculate(r,ctx,PS2_NATIVE_SCALE)) {++native_transforms;return;}
#endif
    func_80036B6C_original(r,ctx);
}
void func_8003D788(uint8_t *r,recomp_context *ctx) {
#ifdef PS2_NATIVE_BATTLE
    uint32_t matrix=(uint32_t)ctx->r5;
    uint32_t start=native_actor?native_word(r,0x800d1c70):0;
#endif
#ifdef PS2_NATIVE_BATTLE
    if(!native_material_enabled||!native_material_setup(r,ctx)){
        if(native_material_enabled)++native_material_fallbacks;
        NATIVE_STATE_ORIGINAL(func_8003D788_original);
    }
#else
    func_8003D788_original(r,ctx);
#endif
#ifdef PS2_NATIVE_BATTLE
    if(native_actor) {
        uint32_t end=native_word(r,0x800d1c70),state=native_word(r,0x80127aa8);
        /* Retain material commands and bookkeeping. The cache is valid for
         * the virtual native traversal, then invalidated when the actor ends. */
        if((state&0xff800003u)==0x80000000u&&(state&0x7fffff)<=0x7fffd8u&&native_word(r,state+12)==matrix) {
            native_last_matrix=matrix;native_last_matrix_cache=state+12;
            bool known=false;for(unsigned i=0;i<native_matrix_cache_count;i++)known|=native_matrix_caches[i]==state+12;
            if(!known) {
                if(native_matrix_cache_count<16)native_matrix_caches[native_matrix_cache_count++]=state+12;
                else native_write(r,state+12,0);
            }
            if(end>=start+8&&native_word(r,end-8)==0xda380003u&&native_word(r,end-4)==(matrix&0x1fffffffu)) {
                native_write(r,0x800d1c70,end-8);++native_matrices;
            }
        }
    }
#endif
}
}
#ifdef PS2_NATIVE_BATTLE
/* Console A/B switches: each line of the file names a C adapter group to turn
 * off at startup (or "all"); turned-off groups use the original routines. */
extern "C" void ps2_native_switches(const char *path,char *applied,size_t cap) {
    struct {const char *name;bool *flag;} groups[]={
        {"scene",&native_scene_enabled},{"graph",&native_graph_enabled},{"bones",&native_bones_enabled},
        {"temporaries",&native_temporaries_enabled},{"pose",&native_pose_enabled},{"clips",&native_clips_enabled},
        {"transform",&native_general_enabled},{"state",&native_state_enabled},{"frontend",&native_frontend_enabled},
        {"camera",&native_camera_enabled},{"render",&native_render_enabled},{"scene_render",&native_scene_render_enabled},
        {"material",&native_material_enabled},{"lighting",&native_lighting_enabled},{"model_effect",&native_model_effect_enabled},
        {"effect_model",&native_effect_model_enabled},{"particle",&native_particle_enabled},{"controller",&native_controller_enabled}};
    if(applied&&cap)applied[0]=0;
    /* Without the file every group is off: measured on the console (gpr32,
     * -O2), the recompiled originals cost less than these adapters (e.g.
     * 8003C080 1.5 % of the game thread against 9 %, state_import 5 % gone).
     * An empty native-off.txt turns them all back on. */
    FILE *f=path?std::fopen(path,"r"):nullptr;
    if(!f){
        for(auto &g:groups)*g.flag=false;
        if(applied&&cap>=4)std::strcpy(applied,"all (sin native-off.txt)");
        return;
    }
    char line[64];
    while(std::fgets(line,sizeof(line),f)){
        char name[48]={0};if(std::sscanf(line,"%47s",name)!=1||name[0]=='#')continue;
        if(!std::strcmp(name,"profile")){native_profile_enabled=true;
            if(applied&&std::strlen(applied)+9<cap){if(applied[0])std::strcat(applied," ");std::strcat(applied,"+profile");}continue;}
        for(auto &g:groups)if(!std::strcmp(name,"all")||!std::strcmp(name,g.name)){
            *g.flag=false;
            if(applied&&std::strlen(applied)+std::strlen(g.name)+2<cap){if(applied[0])std::strcat(applied," ");std::strcat(applied,g.name);}
        }
    }
    std::fclose(f);
}
#endif
