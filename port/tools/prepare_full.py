"""Ajusta el C generado del juego completo antes de compilarlo.

- Renombra la definición de las funciones que dispatch.cpp envuelve
  (func_80002210: reubicación de fragmentos, común a todos los cargadores).
- Genera alias para entradas estáticas declaradas sin cuerpo propio.
Es idempotente: se puede ejecutar tras cada recompilación."""
import pathlib, re, sys

gen = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else 'port/generated-min')
WRAP = ['func_8006FBC4','func_8006ED10','func_8006F658','func_8006E2F8','func_8006EB54','func_8006E1C8','func_8006DEBC','func_8006EA18','func_8006F23C','func_8006F438','func_8006F548','func_8006F720','func_8006F83C','func_8006F9B0','func_81005AC0','func_8006FF80','func_8007065C','func_81005524','func_81004818','func_80070A4C','func_80070FDC','func_80071068','func_80070F30','func_80070DEC','func_810033DC','func_8003DAF0','func_810020E0','func_8003F54C','func_800707D0','func_80070860','func_81003F44','func_81003DAC','func_81003680','func_81005F80','func_810039CC','func_81003A74','func_81003B78','func_81003C30','func_81003CC0','func_81005DB4','func_81005F38', 'func_80002210', 'func_8003A2C8', 'func_8003A370', 'func_8003B350', 'func_8003DA20', 'func_80036F0C', 'func_8003D888',
        'func_8003E8C8', 'func_800365B8', 'func_80036430', 'func_80036A38', 'func_80036C6C', 'func_80039204', 'func_8003B6D8',
        'func_8003A440','func_8003A7CC','func_8003C370','func_8003B534','func_8003B5AC','func_8003BEF0','func_8003BF9C','func_8003C2D8','func_8003C344','func_8003AC84','func_8003B03C','func_8003ADA4','func_8003B044','func_8003B218','func_8003AC8C','func_8003A7F4','func_80039070','func_800393C0','func_8003A960','func_8003A9CC','func_8003AA58','func_8003C390','func_8003C9B8','func_8003C10C','func_8003DB38','func_8003DD2C','func_8003CD84','func_8003A14C','func_80007090','func_80039700','func_800398F8','func_80039D20','func_80007444','func_8000766C','func_8003AB68','func_8003ABFC','func_8003946C','func_8003A4CC','func_8003BCB4','func_8003BC48','func_8003C080','func_8003B48C',
        'func_8003B600','func_8003B690','func_8003B9F0','func_800392B8',
        'func_8003E6DC','func_8003EAEC','func_8003EAFC','func_8003EB74','func_8003EB84','func_8003EBA4','func_8003EC04',
        'func_8003EC34','func_8003EC54','func_8003ECA8','func_8003EECC','func_8003EEDC','func_8003EF48','func_8003EF60',
        'func_8003EF70','func_8003EF80','func_8003EFA0','func_8003EFBC',
        'func_8003E7A0','func_8003E7B0','func_8003E8A8','func_8003ED08','func_8003ED18','func_8003EE00','func_8003EE20',
        'func_80037B08',  # recoloreo de texturas: full/native_recolor.c
        'func_8000B6C0',  # descompresor Yay0: full/native_yay0.c
        'func_8000BEB8',  # bloque Huffman de los fondos JPEG: full/native_jpeg.c
        'func_80062F98', 'func_80063044', 'func_80063F4C', 'func_80063C90', 'func_80064248', 'func_80063F18', 'func_800632CC',  # búsquedas inversas en tablas de códigos: full/native_charmap.c
        'func_80044270', 'func_82603D70',  # rectángulos y estela de combate: full/native_rect.c
        'func_80062DD4', 'func_8413F498']  # precisión del movimiento en el cuadro de información: full/native_accuracy.c
UNWRAP = ['func_8006FBC4','func_8006ED10','func_8006F658','func_8006E2F8','func_8006EB54','func_8006E1C8','func_8006DEBC','func_8006EA18','func_8006F23C','func_8006F438','func_8006F548','func_8006F720','func_8006F83C','func_8006F9B0','func_81005AC0','func_8006FF80','func_8007065C','func_81005524','func_81004818','func_80070A4C','func_80070FDC','func_80071068','func_80070F30','func_80070DEC','func_810033DC','func_8003DAF0','func_810020E0','func_8003F54C','func_800707D0','func_80070860','func_81003F44','func_81003DAC','func_81003680','func_81005F80','func_810039CC','func_81003A74','func_81003B78','func_81003C30','func_81003CC0','func_81005DB4','func_81005F38', 'func_80004718']  # envuelta en versiones anteriores
# N64Recomp no borra los funcs_*.c que sobran de una recompilación anterior con
# más archivos: se reconocen por ser más antiguos que el funcs.h actual.
header_time = (gen / 'funcs.h').stat().st_mtime
for stale in gen.glob('funcs_*.c'):
    if stale.name != 'funcs_alias.c' and stale.stat().st_mtime < header_time - 120:
        print('obsoleto, borrado:', stale.name)
        stale.unlink()
files = sorted(gen.glob('funcs_*.c'))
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
    if hits != 1:
        sys.exit(f'{name} aparece en {hits} archivos, se esperaba 1')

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
# `jalr $t8` en 0x8150A828 (retorno 0x8150A830), pero los hooks hacen ellos
# mismos lbu/sll y vuelven con `j 0x8150A838`. Sin aceptar esa vuelta como
# retorno, cada instrucción GB abre un despachador anidado y pierde el
# host_return_target del llamante residente.
HOOK_RET = re.compile(r'(\n( *)if \(ctx->tailcall_target == 0x8150A830u\) \{\n.*?goto L_8150A830;\n\2\}\n)', re.S)
hooked = 0
for path in files:
    text = path.read_text()
    if 'tailcall_target == 0x8150A830u' not in text or 'tailcall_target == 0x8150A838u' in text:
        continue
    def add_hook_return(m):
        global hooked
        hooked += 1
        return m.group(1) + m.group(1)[1:].replace('8150A830', '8150A838')
    # Solo en funciones que tienen la etiqueta L_8150A838.
    parts = re.split(r'(?=^RECOMP_FUNC void )', text, flags=re.M)
    new = ''.join(HOOK_RET.sub(add_hook_return, f) if '\nL_8150A838:' in f else f for f in parts)
    if new != text:
        path.write_text(new)
print(hooked, 'retornos de hook del GB Tower')
# Los hooks y otras rutinas del intérprete no vuelven a su retorno (saltan a
# 0x8150A81C, 0x8150A754...): en todas las llamadas del módulo 276, un salto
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

# Bucle de la CPU GB (como psr_gbtower_cpu.c de Stadium 1): en 0x8150A84C,
# `jalr $v1, $ra` llama al manejador del opcode, que vuelve con
# `j 0x8150A854`. Recompilado eran dos saltos de cola por instrucción GB (al
# manejador y de vuelta a la cabeza del bucle), cada uno pasando por el
# despachador. Aquí se llama al manejador directamente con
# host_return_target = 0x8150A854 y el bucle sigue en la misma función.
# Dentro del módulo, `goto L_8150A854` con ese host_return_target pasa a ser
# un return: es la misma semántica (el llamante sigue justo ahí) y evita que
# un manejador que comparte función con una copia del bucle lo continúe dentro
# de sí mismo. ps2_gbt_depth limita el anidamiento si aun así ocurre.
JALR_SITE = re.compile(
    r'(?P<ind> +)ctx->r3 = 0x8150A854u;\n'
    r'(?P<slot>(?P=ind)// 0x8150A850: addu        \$s6, \$s6, \$t1\n(?P=ind)ctx->r22 = ADD32\(ctx->r22, ctx->r9\);\n)'
    r'(?P=ind)recomp_request_tailcall\(ctx, \(gpr\)\(int32_t\)ctx->r31\);\n'
    r'(?P=ind)return;\n'
    r'(?P=ind)// 0x8150A850: addu        \$s6, \$s6, \$t1\n(?P=ind)ctx->r22 = ADD32\(ctx->r22, ctx->r9\);\n')
def direct_call(m):
    i = m.group('ind')
    return (f'{i}ctx->r3 = 0x8150A854u;\n' + m.group('slot') +
            f'{i}PS2_GBT_STAT(ctx);\n'
            f'{i}if (ps2_gbt_depth >= 8u) {{ recomp_request_tailcall(ctx, (gpr)(int32_t)ctx->r31); return; }}\n'
            f'{i}{{   /* GB Tower: manejador del opcode llamado aquí (prepare_full.py) */\n'
            f'{i}    uint32_t gbt_prev = ctx->host_return_target, gbt_pc0 = (uint32_t)ctx->r22, gbt_op = (uint32_t)ctx->r14 & 0xFFu;\n'
            f'{i}    ctx->host_return_target = 0x8150A854u; ps2_gbt_depth++;\n'
            f'{i}    LOOKUP_FUNC(ctx->r31)(rdram, ctx);\n'
            f'{i}    ps2_gbt_depth--; ctx->host_return_target = gbt_prev;\n'
            f'{i}    if (ctx->tailcall_pending) {{\n'
            f'{i}        if (ctx->tailcall_target != 0x8150A854u) return;\n'
            f'{i}        ctx->tailcall_pending = 0; ctx->tailcall_target = 0; ctx->tailcall_func = 0;\n'
            f'{i}    }}\n'
            f'{i}    if ((uint32_t)ctx->r22 < gbt_pc0 || gbt_op == 0x76u) ps2_gbt_loop(ctx, gbt_op, gbt_pc0);\n'
            f'{i}    if (ps2_gbt_run(rdram, ctx)) return;\n'
            f'{i}}}\n')
LOOP_GOTO = 'goto L_8150A854;'
LOOP_GOTO_GUARDED = '{ if (ctx->host_return_target == 0x8150A854u) return; goto L_8150A854; }'
direct = guarded = 0
for path in files:
    text = path.read_text()
    if '0x8150A854u' not in text:
        continue
    parts = re.split(r'(?=^RECOMP_FUNC void )', text, flags=re.M)
    for i, f in enumerate(parts):
        m = re.match(r'RECOMP_FUNC void (\w+)\(', f)
        if not (m and m.group(1) in gb_funcs):
            continue
        f, n = JALR_SITE.subn(direct_call, f)
        direct += n
        if 'host_return_target == 0x8150A854u) return; goto L_8150A854;' not in f:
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
(gen / 'files.txt').write_text('\n'.join(listing) + '\n')
print(len(listing), 'archivos generados')
# GB Tower: las esperas de SIG3 ceden como el bucle Idle en vez de girar sobre
# checkpoints (ps2_gbt_spin_idle, runtime.c): 0x8150B728 al acabar cada cuadro
# y 0x81508524 con el núcleo GB en pausa (el menú del C-stick arriba).
spin = 0
for path in files:
    text = path.read_text()
    new = text
    for pc in ('8150B72C', '81508528'):
        old = f'RECOMP_LOOP_CHECKPOINT_VRAM(0x{pc}u)'
        spin += new.count(old)
        new = new.replace(old, f'ps2_gbt_spin_idle(0x{pc}u);')
    if new != text:
        path.write_text(new)
if spin:
    print(spin, 'esperas de SIG3 del GB Tower como ociosas')
# GB Tower: con Gambatte arrancado (ps2_gbnative), la torre sigue (marco, barra
# "Loading...", reloj) pero sin su CPU GB: en 0x81508490 lee el byte del menú
# (sección + 0x2FC82) y, si no es 0, no llama a 0x81509FB4 (la porción de CPU
# GB del cuadro) y solo espera la tarea RSP anterior, como con el menú abierto.
# ps2_gbt_cpu_paused (runtime.c) toma ese mismo camino sin abrir el menú.
GBT_PAUSE_OLD = '    ctx->r12 = MEM_BU(ctx->r12, (int16_t)RELOC_LO16(276, 0X2FC82));\n    // 0x81508494: bne'
GBT_PAUSE_NEW = '    ctx->r12 = MEM_BU(ctx->r12, (int16_t)RELOC_LO16(276, 0X2FC82));\n    if (ps2_gbt_cpu_paused) ctx->r12 = 1;\n    // 0x81508494: bne'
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
