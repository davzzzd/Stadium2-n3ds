#ifndef PS2_ROM_H
#define PS2_ROM_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
typedef struct { FILE *file; uint32_t base,size; } Ps2Source;
/* Serialized access; one caller owns this reader and its scratch buffer. */
/* Caché opcional de bloques de 32 KiB (ps2_rom_cache): cada lectura de la SD
 * cuesta milisegundos en 3DS, y el juego hace muchas DMA pequeñas y lecturas
 * directas de palabras del cartucho. */
typedef struct {
    Ps2Source source[4]; unsigned count; uint8_t *scratch;
    uint8_t *cache; int32_t *slot_of; uint32_t *block_of; uint8_t *used;
    unsigned slots, hand, blocks; uint32_t hits, misses;
    uint8_t *extra; unsigned heap_slots;   /* huecos fuera de `cache` (memoria del llamador) */
    /* Fallos de caché repartidos entre varios FILE de la fuente 0 (ps2_rom_handles):
     * cada uno sigue hacia delante desde su última lectura. */
    FILE *handle[8]; uint32_t handle_pos[8], handle_age[8]; unsigned handles, clock;
    /* Diagnóstico opcional: el fallo más lento desde la última consulta. */
    uint64_t (*ticks)(void); uint64_t miss_max; uint32_t miss_max_offset, miss_max_jump; unsigned miss_max_handle;
    /* Lectura anticipada (ps2_rom_readahead): un fallo justo después del último
     * bloque pedido lee de una vez hasta `ahead` bloques seguidos que falten.
     * `reads` cuenta las lecturas de la SD (misses, los bloques). */
    uint8_t *ahead_buf; unsigned ahead; uint32_t last_block, reads;
    /* Bloques fijos: nunca salen de la caché. Un fallo más lento que pin_slow
     * ticks fija su bloque (hasta pin_max) y avisa con on_slow. */
    uint8_t *pinned; unsigned pins, pin_max; uint64_t pin_slow; void (*on_slow)(uint32_t offset, uint64_t ticks);
    /* Diagnóstico de fallos: `seen` marca los bloques leídos alguna vez; un
     * fallo es nuevo (primera lectura) o repetido (el bloque salió de la
     * caché). miss_log guarda los bloques pedidos desde la última consulta
     * (bit 15: repetido) hasta 64; el que consulta pone miss_log_n a 0. */
    uint8_t *seen; uint32_t miss_new, miss_again; uint16_t miss_log[64]; unsigned miss_log_n;
    /* Lectura anticipada en otro hilo (ps2_rom_insert): candado opcional
     * alrededor de la caché; `filled` cuenta los huecos ocupados. */
    void (*lock)(void *); void (*unlock)(void *); void *lock_ctx; unsigned filled; uint32_t inserted;
    /* Con learn_on, los bloques leídos por primera vez quedan en learn para
     * quien los recoja (ps2_rom_take_learned): la lectura anticipada aprende. */
    bool learn_on; uint16_t learn[256]; unsigned learn_n;
    /* Diagnóstico: cada lectura de la SD de un fallo, con lo que tardó (ticks)
     * y el lector (UINT32_MAX: el FILE principal). Opcional. */
    void (*on_miss)(uint32_t offset, uint64_t ticks, unsigned handle);
} Ps2Rom;
bool ps2_rom_init(Ps2Rom *);
void ps2_rom_close(Ps2Rom *);
bool ps2_rom_add(Ps2Rom *,const char *,uint32_t,uint32_t);
bool ps2_rom_read(Ps2Rom *,uint32_t,void *,size_t);
/* Reserva `bytes` de caché (múltiplo de 32 KiB) para la fuente que empieza en 0. */
bool ps2_rom_cache(Ps2Rom *,size_t bytes);
/* Como ps2_rom_cache, más `extra_bytes` de memoria del llamador (no se libera aquí). */
bool ps2_rom_cache_ex(Ps2Rom *,size_t bytes,void *extra,size_t extra_bytes);
/* Igual, con `buf` (bytes, de malloc) en vez de pedirla; si falla, buf sigue siendo del llamador. */
bool ps2_rom_cache_buf(Ps2Rom *,void *buf,size_t bytes,void *extra,size_t extra_bytes);
void *ps2_rom_take_cache(Ps2Rom *,size_t *bytes);
/* Devuelve al montón `bytes` (redondeado a 32 KiB) de la parte de la caché
 * que está en él: los bloques que había ahí salen (y los fijos dejan de
 * serlo). Para cuando falta memoria. Devuelve los bytes liberados. */
size_t ps2_rom_cache_shrink(Ps2Rom *,size_t bytes);
/* Lee a la caché los bloques de [from, to); devuelve cuántos. */
unsigned ps2_rom_preload(Ps2Rom *,uint32_t from,uint32_t to);
/* Abre `n` (hasta 8) FILE sin búfer del archivo de la fuente 0 para los fallos de caché. */
unsigned ps2_rom_handles(Ps2Rom *,const char *path,unsigned n);
/* Lectura anticipada de hasta `n` bloques (1 = sin ella); devuelve la que queda. */
unsigned ps2_rom_readahead(Ps2Rom *,unsigned n);
/* Lee el bloque de `offset` a la caché y lo deja fijo; false si no cabe o falla. */
bool ps2_rom_pin(Ps2Rom *,uint32_t offset);
/* true si el bloque de `offset` está en la caché. */
bool ps2_rom_cached(Ps2Rom *,uint32_t offset);
/* Mete en la caché el bloque de `offset` ya leído por otro hilo (32 KiB en
 * `data`), sin expulsar nada: false si ya estaba o quedan menos de `spare`
 * huecos libres. */
bool ps2_rom_insert(Ps2Rom *,uint32_t offset,const uint8_t *data,unsigned spare);
/* Copia en `out` (hasta `cap`) los bloques aprendidos desde la última vez y los olvida. */
unsigned ps2_rom_take_learned(Ps2Rom *,uint16_t *out,unsigned cap);
bool ps2_rom_dma(Ps2Rom *,uint32_t,uint8_t *,size_t,uint32_t,size_t);
bool ps2_rom_validate(Ps2Rom *);
bool ps2_rom_prepare(Ps2Rom *,uint8_t *,size_t);
#endif
