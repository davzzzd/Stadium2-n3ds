"""Ajusta el C generado del juego completo antes de compilarlo.

- Renombra la definición de las funciones que dispatch.cpp envuelve
  (func_80002200: reubicación de fragmentos, común a todos los cargadores).
- Genera alias para entradas estáticas declaradas sin cuerpo propio.
Es idempotente: se puede ejecutar tras cada recompilación."""
import pathlib, re, sys

gen = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else 'port/generated-min')
WRAP = ['func_800713C4','func_80070510','func_80070E58','func_8006FAF8','func_80070354','func_8006F9C8','func_8006F6BC','func_80070218','func_80070A3C','func_80070C38','func_80070D48','func_80070F20','func_8007103C','func_800711B0','func_81005AC0','func_80071780','func_80071E5C','func_81005524','func_81004818','func_8007224C','func_800727DC','func_80072868','func_80072730','func_800725EC','func_810033DC','func_8003D9F0','func_810020E0','func_8003F44C','func_80071FD0','func_80072060','func_81003F44','func_81003DAC','func_81003680','func_81005F80','func_810039CC','func_81003A74','func_81003B78','func_81003C30','func_81003CC0','func_81005DB4','func_81005F38', 'func_80002200', 'func_8003A1C8', 'func_8003A270', 'func_8003B250', 'func_8003D920', 'func_80036E0C', 'func_8003D788',
        'func_8003E7C8', 'func_800364B8', 'func_80036330', 'func_80036938', 'func_80036B6C', 'func_80039104', 'func_8003B5D8',
        'func_8003A340','func_8003A6CC','func_8003C270','func_8003B434','func_8003B4AC','func_8003BDF0','func_8003BE9C','func_8003C1D8','func_8003C244','func_8003AB84','func_8003AF3C','func_8003ACA4','func_8003AF44','func_8003B118','func_8003AB8C','func_8003A6F4','func_80038F70','func_800392C0','func_8003A860','func_8003A8CC','func_8003A958','func_8003C290','func_8003C8B8','func_8003C00C','func_8003DA38','func_8003DC2C','func_8003CC84','func_8003A04C','func_80006FB0','func_80039600','func_800397F8','func_80039C20','func_80007364','func_8000758C','func_8003AA68','func_8003AAFC','func_8003936C','func_8003A3CC','func_8003BBB4','func_8003BB48','func_8003BF80','func_8003B38C',
        'func_8003B500','func_8003B590','func_8003B8F0','func_800391B8',
        'func_8003E5DC','func_8003E9EC','func_8003E9FC','func_8003EA74','func_8003EA84','func_8003EAA4','func_8003EB04',
        'func_8003EB34','func_8003EB54','func_8003EBA8','func_8003EDCC','func_8003EDDC','func_8003EE48','func_8003EE60',
        'func_8003EE70','func_8003EE80','func_8003EEA0','func_8003EEBC',
        'func_8003E6A0','func_8003E6B0','func_8003E7A8','func_8003EC08','func_8003EC18','func_8003ED00','func_8003ED20',
        'func_80037A08',  # recoloreo de texturas: full/native_recolor.c
        'func_8000B5E0',  # descompresor Yay0: full/native_yay0.c
        'func_8000BDD8',  # bloque Huffman de los fondos JPEG: full/native_jpeg.c
        'func_80063A08', 'func_80063AB4', 'func_800649BC', 'func_80064700', 'func_80064CB8', 'func_80064988', 'func_80063D3C',  # búsquedas inversas en tablas de códigos: full/native_charmap.c
        'func_80044170', 'func_82603D30',  # rectángulos y estela de combate: full/native_rect.c
        'func_80063844', 'func_8413F2B4']  # precisión del movimiento en el cuadro de información: full/native_accuracy.c
UNWRAP = ['func_800713C4','func_80070510','func_80070E58','func_8006FAF8','func_80070354','func_8006F9C8','func_8006F6BC','func_80070218','func_80070A3C','func_80070C38','func_80070D48','func_80070F20','func_8007103C','func_800711B0','func_81005AC0','func_80071780','func_80071E5C','func_81005524','func_81004818','func_8007224C','func_800727DC','func_80072868','func_80072730','func_800725EC','func_810033DC','func_8003D9F0','func_810020E0','func_8003F44C','func_80071FD0','func_80072060','func_81003F44','func_81003DAC','func_81003680','func_81005F80','func_810039CC','func_81003A74','func_81003B78','func_81003C30','func_81003CC0','func_81005DB4','func_81005F38', 'func_800046F8']  # envuelta en versiones anteriores
# N64Recomp no borra los funcs_*.c que sobran de una recompilación anterior con
# más archivos: se reconocen por ser más antiguos que el funcs.h actual.
header_time = (gen / 'funcs.h').stat().st_mtime
for stale in gen.glob('funcs_*.c'):
    if stale.name != 'funcs_alias.c' and stale.stat().st_mtime < header_time - 120:
        print('obsoleto, borrado:', stale.name)
        stale.unlink()
files = sorted(gen.glob('funcs_*.c'))
jp_missing = []
for name in WRAP + UNWRAP:
    plain, renamed = f'RECOMP_FUNC void {name}(', f'RECOMP_FUNC void {name}_original('
    want_wrapped = name in WRAP
    hits = 0
    for path in files:
        text = path.read_text()
        if (renamed if want_wrapped else plain) in text:
            hits += 1
            continue
        if (plain if want_wrapped else renamed) in text:
            text = text.replace(plain, renamed, 1) if want_wrapped else text.replace(renamed, plain, 1)
            path.write_text(text)
            hits += 1
            print(('envuelto ' if want_wrapped else 'restaurado ') + name, 'en', path.name)
    if hits == 0 and want_wrapped:
        # Versión JP: la función USA no existe (p. ej. el fragmento 26 cambia).
        # El envoltorio de dispatch.cpp sigue existiendo; su _original es un
        # sustituto que aborta (con lo nativo apagado no debería llamarse).
        jp_missing.append(name)
        print('JP: sin', name, '(sustituto)')
        continue
    if hits != 1:
        sys.exit(f'{name} aparece en {hits} archivos, se esperaba 1')

stub_lines = ['#include "recomp.h"', '#include <stdio.h>', '#include <stdlib.h>']
for name in dict.fromkeys(jp_missing):
    stub_lines.append(f'RECOMP_FUNC void {name}_original(uint8_t* rdram, recomp_context* ctx) '
                      f'{{ fprintf(stderr, "JP: {name}_original no existe"); abort(); }}')
(gen / 'jp_stubs.c').write_text(chr(10).join(stub_lines) + chr(10))

# ld/sd de registros enteros: LDG/SDG (recomp.h) conservan la palabra alta con
# registros de 32 bits (PS2_GPR32); con 64 bits son la misma operación.
ldsd = re.compile(r'ctx->r(\d+) = LD\(|SD\(ctx->r(\d+), ')
for path in files:
    text = path.read_text()
    new = ldsd.sub(lambda m: f'LDG({m[1]}, ' if m[1] else f'SDG({m[2]}, ', text)
    if new != text:
        path.write_text(new)
        print('LDG/SDG en', path.name)

# PS2_PROF_FN (recomp.h): la dirección de la función al entrar y al volver de
# cada llamada, para el muestreo del hilo del juego en la 3DS (PS2_GAME_PROF).
entry = re.compile(r'^(RECOMP_FUNC void (?:func|static_\d+)_([0-9A-F]{8})(?:_original)?\(uint8_t\* rdram, recomp_context\* ctx\) \{)$', re.M)
back = 'ctx->host_return_target = recomp_prev_host_return;'
for path in files:
    text = path.read_text()
    if 'PS2_PROF_FN(' in text:
        continue
    out, vram = [], None
    for line in text.split('\n'):
        m = entry.match(line)
        if m:
            vram = m[2]
            out.append(f'{line} PS2_PROF_FN(0x{vram}u);')
            continue
        if line.startswith('RECOMP_FUNC'):
            vram = None
        if vram and line.strip() == back:
            out.append(f'{line} PS2_PROF_FN(0x{vram}u);')
            continue
        out.append(line)
    new = '\n'.join(out)
    if new != text:
        path.write_text(new)

# GB Tower (módulo 276): el bucle de la CPU GB llama al hook de $t8 con
# `jalr $t8` en 0x8150A558 (retorno 0x8150A560), pero los hooks hacen ellos
# mismos lbu/sll y vuelven con `j 0x8150A568`. Sin aceptar esa vuelta como
# retorno, cada instrucción GB abre un despachador anidado y pierde el
# host_return_target del llamante residente.
HOOK_RET = re.compile(r'(\n( *)if \(ctx->tailcall_target == 0x8150A560u\) \{\n.*?goto L_8150A560;\n\2\}\n)', re.S)
hooked = 0
for path in files:
    text = path.read_text()
    if 'tailcall_target == 0x8150A560u' not in text or 'tailcall_target == 0x8150A568u' in text:
        continue
    def add_hook_return(m):
        global hooked
        hooked += 1
        return m.group(1) + m.group(1)[1:].replace('8150A830', '8150A838')
    # Solo en funciones que tienen la etiqueta L_8150A568.
    parts = re.split(r'(?=^RECOMP_FUNC void )', text, flags=re.M)
    new = ''.join(HOOK_RET.sub(add_hook_return, f) if '\nL_8150A568:' in f else f for f in parts)
    if new != text:
        path.write_text(new)
print(hooked, 'retornos de hook del GB Tower')
# Los hooks y otras rutinas del intérprete no vuelven a su retorno (saltan a
# 0x8150A54C, 0x8150A484...): en todas las llamadas del módulo 276, un salto
# pendiente que no es el retorno sube al despachador exterior en vez de anidar
# uno nuevo. Es seguro: el estado está en ctx y cada retorno de jal/jalr del
# módulo tiene entrada de despacho (force_function_vrams).
BUBBLE = 'if (ctx->tailcall_dispatching >= 64u) {'
BUBBLE_HOOK = 'if (1) { /* GB Tower: sin anidar despachadores */'
overlays = (gen / 'recomp_overlays.inl').read_text()
start = overlays.index('section_276_frag_81500000_funcs[] = {')
gb_funcs = set(re.findall(r'\.func = (\w+),', overlays[start:overlays.index('};', start)]))
flat = 0
for path in files:
    text = path.read_text()
    if BUBBLE not in text:
        continue
    parts = re.split(r'(?=^RECOMP_FUNC void )', text, flags=re.M)
    for i, f in enumerate(parts):
        m = re.match(r'RECOMP_FUNC void (\w+)\(', f)
        if m and m.group(1) in gb_funcs and BUBBLE in f:
            flat += f.count(BUBBLE)
            parts[i] = f.replace(BUBBLE, BUBBLE_HOOK)
    new = ''.join(parts)
    if new != text:
        path.write_text(new)
print(flat, 'llamadas del GB Tower sin anidar')

# Bucle de la CPU GB (como psr_gbtower_cpu.c de Stadium 1): en 0x8150A57C,
# `jalr $v1, $ra` llama al manejador del opcode, que vuelve con
# `j 0x8150A584`. Recompilado eran dos saltos de cola por instrucción GB (al
# manejador y de vuelta a la cabeza del bucle), cada uno pasando por el
# despachador. Aquí se llama al manejador directamente con
# host_return_target = 0x8150A584 y el bucle sigue en la misma función.
# Dentro del módulo, `goto L_8150A584` con ese host_return_target pasa a ser
# un return: es la misma semántica (el llamante sigue justo ahí) y evita que
# un manejador que comparte función con una copia del bucle lo continúe dentro
# de sí mismo. ps2_gbt_depth limita el anidamiento si aun así ocurre.
JALR_SITE = re.compile(
    r'(?P<ind> +)ctx->r3 = 0x8150A584u;\n'
    r'(?P<slot>(?P=ind)// 0x8150A580: addu        \$s6, \$s6, \$t1\n(?P=ind)ctx->r22 = ADD32\(ctx->r22, ctx->r9\);\n)'
    r'(?P=ind)recomp_request_tailcall\(ctx, \(gpr\)\(int32_t\)ctx->r31\);\n'
    r'(?P=ind)return;\n'
    r'(?P=ind)// 0x8150A580: addu        \$s6, \$s6, \$t1\n(?P=ind)ctx->r22 = ADD32\(ctx->r22, ctx->r9\);\n')
def direct_call(m):
    i = m.group('ind')
    return (f'{i}ctx->r3 = 0x8150A584u;\n' + m.group('slot') +
            f'{i}PS2_GBT_STAT(ctx);\n'
            f'{i}if (ps2_gbt_depth >= 8u) {{ recomp_request_tailcall(ctx, (gpr)(int32_t)ctx->r31); return; }}\n'
            f'{i}{{   /* GB Tower: manejador del opcode llamado aquí (prepare_full.py) */\n'
            f'{i}    uint32_t gbt_prev = ctx->host_return_target, gbt_pc0 = (uint32_t)ctx->r22, gbt_op = (uint32_t)ctx->r14 & 0xFFu;\n'
            f'{i}    ctx->host_return_target = 0x8150A584u; ps2_gbt_depth++;\n'
            f'{i}    LOOKUP_FUNC(ctx->r31)(rdram, ctx);\n'
            f'{i}    ps2_gbt_depth--; ctx->host_return_target = gbt_prev;\n'
            f'{i}    if (ctx->tailcall_pending) {{\n'
            f'{i}        if (ctx->tailcall_target != 0x8150A584u) return;\n'
            f'{i}        ctx->tailcall_pending = 0; ctx->tailcall_target = 0; ctx->tailcall_func = 0;\n'
            f'{i}    }}\n'
            f'{i}    if ((uint32_t)ctx->r22 < gbt_pc0 || gbt_op == 0x76u) ps2_gbt_loop(ctx, gbt_op, gbt_pc0);\n'
            f'{i}    if (ps2_gbt_run(rdram, ctx)) return;\n'
            f'{i}}}\n')
LOOP_GOTO = 'goto L_8150A584;'
LOOP_GOTO_GUARDED = '{ if (ctx->host_return_target == 0x8150A584u) return; goto L_8150A584; }'
direct = guarded = 0
for path in files:
    text = path.read_text()
    if '0x8150A584u' not in text:
        continue
    parts = re.split(r'(?=^RECOMP_FUNC void )', text, flags=re.M)
    for i, f in enumerate(parts):
        m = re.match(r'RECOMP_FUNC void (\w+)\(', f)
        if not (m and m.group(1) in gb_funcs):
            continue
        f, n = JALR_SITE.subn(direct_call, f)
        direct += n
        if 'host_return_target == 0x8150A584u) return; goto L_8150A584;' not in f:
            guarded += f.count(LOOP_GOTO)
            f = f.replace(LOOP_GOTO, LOOP_GOTO_GUARDED)
        parts[i] = f
    new = ''.join(parts)
    if new != text:
        path.write_text(new)
print(direct, 'llamadas directas a manejadores del GB Tower;', guarded, 'vueltas al bucle como return')
# Sitios ya parcheados antes de existir la estadística (PS2_GBT_STAT, recomp.h).
stat = 0
for path in files:
    text = path.read_text()
    if '/* GB Tower: manejador del opcode llamado' not in text or 'PS2_GBT_STAT(ctx);' in text:
        continue
    new = re.sub(r'(\n( *))(if \(ps2_gbt_depth >= 8u\))', lambda m: m.group(1) + 'PS2_GBT_STAT(ctx);' + m.group(1) + m.group(3), text)
    stat += new.count('PS2_GBT_STAT(ctx);')
    path.write_text(new)
if stat:
    print(stat, 'puntos de estadistica del GB Tower')
# Plegado de esperas (ps2_gbt_loop, runtime.c) en sitios ya parcheados: tras
# un HALT o un salto atrás, el bucle GB se salta iteraciones idénticas.
FOLD_SITE = re.compile(
    r'(?P<i> +)    uint32_t gbt_prev = ctx->host_return_target;\n'
    r'(?P<mid>(?:(?P=i)    .*\n)*?)'
    r'(?P=i)    }\n(?P=i)}\n')
def add_fold(m):
    i = m.group('i')
    return (f'{i}    uint32_t gbt_prev = ctx->host_return_target, gbt_pc0 = (uint32_t)ctx->r22, gbt_op = (uint32_t)ctx->r14 & 0xFFu;\n' +
            m.group('mid') + f'{i}    }}\n{i}    if ((uint32_t)ctx->r22 < gbt_pc0 || gbt_op == 0x76u) ps2_gbt_loop(ctx, gbt_op, gbt_pc0);\n{i}}}\n')
fold = 0
for path in files:
    text = path.read_text()
    if 'uint32_t gbt_prev = ctx->host_return_target;' not in text:
        continue
    new, n = FOLD_SITE.subn(add_fold, text)
    fold += n
    path.write_text(new)
if fold:
    print(fold, 'plegados de espera del GB Tower')
# Condición anterior (llamaba en cada instrucción): solo HALT o salto atrás.
OLD_FOLD = 'if ((uint32_t)ctx->r22 <= gbt_pc0) ps2_gbt_loop('
NEW_FOLD = 'if ((uint32_t)ctx->r22 < gbt_pc0 || gbt_op == 0x76u) ps2_gbt_loop('
for path in files:
    text = path.read_text()
    if OLD_FOLD in text:
        path.write_text(text.replace(OLD_FOLD, NEW_FOLD))
# Bucle GB en C (ps2_gbt_run, runtime.c) tras el plegado, en sitios ya parcheados.
RUN_SITE = re.compile(r'\n( *)(if \(\(uint32_t\)ctx->r22 < gbt_pc0 \|\| gbt_op == 0x76u\) ps2_gbt_loop\(ctx, gbt_op, gbt_pc0\);)\n(?! *if \(ps2_gbt_run)')
run_sites = 0
for path in files:
    text = path.read_text()
    if 'ps2_gbt_loop(ctx, gbt_op' not in text:
        continue
    new, n = RUN_SITE.subn(lambda m: f'\n{m.group(1)}{m.group(2)}\n{m.group(1)}if (ps2_gbt_run(rdram, ctx)) return;\n', text)
    if n:
        run_sites += n
        path.write_text(new)
if run_sites:
    print(run_sites, 'entradas al bucle GB en C')

# Entradas estáticas declaradas pero no emitidas (coinciden con un gap_*): alias.
header = (gen / 'funcs.h').read_text()
declared = set(re.findall(r'^void (static_\d+_[0-9A-F]+)\(', header, re.M))
gaps = set(re.findall(r'^void (gap_[0-9A-F]+)\(', header, re.M))
defined = set()
for path in files:
    if path.name == 'funcs_alias.c':
        continue
    defined |= set(re.findall(r'^(?:RECOMP_FUNC )?void (\w+)\(', path.read_text(), re.M))
alias = ['#include "recomp.h"', '#include "funcs.h"', 'void ps2full_fail(const char *, uint32_t);']
for name in sorted(declared - defined):
    addr = name.rsplit('_', 1)[1]
    target = f'gap_{addr}'
    if target in gaps:
        alias.append(f'void {name}(uint8_t *rdram, recomp_context *ctx) {{ {target}(rdram, ctx); }}')
    else:
        alias.append(f'void {name}(uint8_t *rdram, recomp_context *ctx) {{ (void)rdram; (void)ctx; ps2full_fail("Entrada estatica sin codigo", 0x{addr}u); }}')
(gen / 'funcs_alias.c').write_text(chr(10).join(alias) + chr(10))
print(len(declared - defined), 'alias de entradas estaticas')
listing = sorted(p.name for p in gen.glob('funcs_*.c'))
# Alias de despacho que N64Recomp genera para módulos sintetizados (p. ej. frag_81500000).
if (gen / 'dispatch_aliases.c').exists() and 'dispatch_alias' in (gen / 'dispatch_aliases.c').read_text():
    listing.append('dispatch_aliases.c')
listing.append('jp_stubs.c')   # versión JP: _original de funciones USA que no existen
(gen / 'files.txt').write_text('\n'.join(listing) + '\n')
print(len(listing), 'archivos generados')
# GB Tower: las esperas de SIG3 ceden como el bucle Idle en vez de girar sobre
# checkpoints (ps2_gbt_spin_idle, runtime.c): 0x8150B458 al acabar cada cuadro
# y 0x81508524 con el núcleo GB en pausa (el menú del C-stick arriba).
spin = 0
for path in files:
    text = path.read_text()
    new = text
    for pc in ('8150B45C', '815082DC'):   # JP (USA 8150B72C, 81508528)
        old = f'RECOMP_LOOP_CHECKPOINT_VRAM(0x{pc}u)'
        spin += new.count(old)
        new = new.replace(old, f'ps2_gbt_spin_idle(0x{pc}u);')
    if new != text:
        path.write_text(new)
if spin:
    print(spin, 'esperas de SIG3 del GB Tower como ociosas')
# GB Tower: con Gambatte arrancado (ps2_gbnative), la torre sigue (marco, barra
# "Loading...", reloj) pero sin su CPU GB: en 0x81508250 lee el byte del menú
# (sección + 0x2FC82) y, si no es 0, no llama a 0x81509CE4 (la porción de CPU
# GB del cuadro) y solo espera la tarea RSP anterior, como con el menú abierto.
# ps2_gbt_cpu_paused (runtime.c) toma ese mismo camino sin abrir el menú.
# JP: el byte del menú está en + 0x2F9C4 y se lee en $t9 (r25) en 0x81508244.
GBT_PAUSE_OLD = '    ctx->r25 = MEM_BU(ctx->r25, (int16_t)RELOC_LO16(276, 0X2F9C4));\n    // 0x81508248: bne'
GBT_PAUSE_NEW = '    ctx->r25 = MEM_BU(ctx->r25, (int16_t)RELOC_LO16(276, 0X2F9C4));\n    if (ps2_gbt_cpu_paused) ctx->r25 = 1;\n    // 0x81508248: bne'
pause = 0
for path in files:
    text = path.read_text()
    if GBT_PAUSE_OLD in text:
        pause += text.count(GBT_PAUSE_OLD)
        path.write_text(text.replace(GBT_PAUSE_OLD, GBT_PAUSE_NEW))
if pause:
    print(pause, 'sitios de pausa de la CPU GB del GB Tower')
# GB Tower, pantalla de elegir cartucho (sección 35): el recuadro "Switch: Load
# Max / Load Little" (func_82800BC8, llamada en 0x8280270C) y su botón C derecha
# (0x82801968) solo van si func_82800B94 devuelve distinto de 0. Con Gambatte
# (ps2_gbt_hide_load) se toma su resultado como 0 en esas dos llamadas: el modo
# de carga solo cambiaba cómo leía el cartucho el emulador original.
GBT_LOAD_SITES = ('L_828026E8:\n    // 0x828026E8: beq         $v0, $zero, L_82802714\n',
                  'L_82801960:\n    // 0x82801960: beq         $v0, $zero, L_8280199C\n')
GBT_LOAD_SET = '    if (ps2_gbt_hide_load) ctx->r2 = 0;\n'
load = 0
for path in files:
    text = path.read_text(); new = text
    for site in GBT_LOAD_SITES:
        label, rest = site.split('\n', 1)
        if site in new:
            new = new.replace(site, label + '\n' + GBT_LOAD_SET + rest, 1); load += 1
    if new != text:
        path.write_text(new)
if load:
    print(load, 'sitios del modo de carga del GB Tower')
