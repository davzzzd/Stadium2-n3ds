"""Recompila con RSPRecomp los microcódigos del GB Tower de Stadium 2.

El GB Tower lanza tareas de tipo 2 (como el audio) cuyo ucode_boot es el
microcódigo entero, con la firma 401A6000 C800207C de la familia
gbTowerMain/gbTowerColorMain de Stadium 1. El módulo 276 (frag_81500000, ROM
0x15877A0 sin comprimir) trae tres, cada uno seguido de su tabla de datos; el
tamaño de arranque de la tarea (OSTask word 3) dice cuál se usa.

Uso: python port/tools/build_gbtower_ucode.py"""
import pathlib, re, subprocess

root = pathlib.Path(__file__).resolve().parents[2]
rom = ((root / 'Pocket Monsters Stadium GS (J).z64')).read_bytes()
out_dir = root / 'port' / 'recomp'
gen_dir = root / 'port' / 'full' / 'gbtower'
gen_dir.mkdir(exist_ok=True)

# Versión rápida, como platform/3ds/tools/gbtower_rsp_fast.py de Stadium 1:
# los registros del RSP en variables locales (escritos al contexto antes de
# cada return) y sin el rastro de PC ni el watchdog de cada bloque. En el ARM11
# eso son una carga/almacenamiento por acceso a registro y ~14 instrucciones
# por bloque de 3-5 reales. La imagen debe quedar idéntica byte a byte.
REGS = [f'r{i}' for i in range(1, 32)] + ['dma_mem_address', 'dma_dram_address', 'jump_target']
TRAIL = re.compile(r'\n    ctx->pc_trail\[ctx->pc_trail_idx & 31\] = 0x[0-9A-F]+;\n    ctx->pc_trail_idx\+\+;')
WATCHDOG = re.compile(r'\n    if \(\+\+ctx->watchdog_count > 100000000ULL\) \{\n.*?\n        return RspExitReason::Watchdog;\n    \}', re.S)
REF_BLOCK = re.compile(r'(    uint32_t&[^\n]*= ctx->r1;.*?uint32_t& jump_target = ctx->jump_target;\n)', re.S)
RETURN = re.compile(r'return (RspExitReason::\w+);')


def fast(text, name):
    trails = len(TRAIL.findall(text))
    text = TRAIL.sub('', text)
    watchdogs = len(WATCHDOG.findall(text))
    text = WATCHDOG.sub('', text)
    assert trails == watchdogs and trails > 0, (name, trails, watchdogs)
    refs = REF_BLOCK.search(text)
    assert refs, name
    local = ''.join(f'    uint32_t {r} = ctx->{r};\n' for r in REGS)
    save = ' '.join(f'ctx->{r} = {r};' for r in REGS)
    text = text[:refs.start()] + local + text[refs.end():]
    body_start = text.index(f'RspExitReason {name}_impl(')
    body_end = text.index(f'RspExitReason {name}(uint8_t* rdram')
    body = RETURN.sub(lambda m: '{ GBT_RSP_SAVE(); return ' + m.group(1) + '; }', text[body_start:body_end])
    assert 'uint32_t&' not in body, name
    return (text[:body_start] + f'#define GBT_RSP_SAVE() do {{ {save} }} while (0)\n' + body +
            '#undef GBT_RSP_SAVE\n' + text[body_end:]), trails


# Los dos bucles más calientes (2/3 de las instrucciones del microcódigo):
# 4 bytes de DMEM pasan por una tabla de halfwords y se escriben 4 halfwords.
# En C leen una palabra y escriben dos (DMEM va por palabras nativas, como la
# RDRAM), con los mismos registros al salir; si algo no está alineado a 4 se
# ejecuta el código original.
LOOP_1904 = re.compile(
    r'L_(?P<a>[0-9A-F]+):\n(?P<body>    // lbu         \$8, 0x0\(\$4\)\n(?:.*\n)*?    // bgez        \$6, L_(?P=a)\n(?:.*\n){3}        goto L_(?P=a);\n    \}\n'
    r'    // sh          \$11, 0x1FE\(\$17\)\n    RSP_MEM_H_STORE\(0X1FE, r17, r11\);\n)')
FAST_1904 = '''L_{a}:
    {{   /* build_gbtower_ucode.py: bucle 0x{a} en C (tabla de halfwords en 0x800) */
        if (!(r4 & 3u) && !((r17 + 0x200u) & 3u)) {
            uint32_t h0, h1, h2, h3;
            do {
                const uint32_t w = *(const uint32_t *)(dmem + (r4 & 0xFFFu));
                h0 = *(const uint16_t *)(dmem + ((0x800u + ((w >> 23) & 0x1FEu)) ^ 2u));
                h1 = *(const uint16_t *)(dmem + ((0x800u + ((w >> 15) & 0x1FEu)) ^ 2u));
                h2 = *(const uint16_t *)(dmem + ((0x800u + ((w >> 7) & 0x1FEu)) ^ 2u));
                h3 = *(const uint16_t *)(dmem + ((0x800u + ((w << 1) & 0x1FEu)) ^ 2u));
                r17 += 8;
                const uint32_t d = (r17 + 0x1F8u) & 0xFFFu;
                *(uint32_t *)(dmem + d) = h0 << 16 | h1;
                *(uint32_t *)(dmem + ((d + 4u) & 0xFFFu)) = h2 << 16 | h3;
                r4 += 4; r6 -= 4;
            } while (RSP_SIGNED(r6) >= 0);
            r8 = h0; r9 = h1; r10 = h2; r11 = h3;
            goto L_{a}_fin;
        }}
    }}
'''
LOOP_15C4 = re.compile(
    r'L_(?P<a>[0-9A-F]+):\n(?P<body>    // lbu         \$8, 0x0\(\$25\)\n(?:.*\n)*?    // bne         \$24, \$13, L_(?P=a)\n(?:.*\n){3}        goto L_(?P=a);\n    \}\n'
    r'    // lui         \$6, 0xA00\n    r6 = S32\(U32\(0XA00\) << 16\);\n)')
FAST_15C4 = '''L_{a}:
    {{   /* build_gbtower_ucode.py: bucle 0x{a} en C (tabla de halfwords en 0x100) */
        if (!(r25 & 3u) && !((r24 + 0x200u) & 3u)) {
            uint32_t h0, h1, h2, h3;
            for (;;) {
                const uint32_t w = *(const uint32_t *)(dmem + (r25 & 0xFFFu));
                h0 = RSP_MEM_HU_LOAD(0x100, w >> 24);
                h1 = RSP_MEM_HU_LOAD(0x100, (w >> 16) & 0xFFu);
                h2 = RSP_MEM_HU_LOAD(0x100, (w >> 8) & 0xFFu);
                h3 = RSP_MEM_HU_LOAD(0x100, w & 0xFFu);
                const uint32_t d = (r24 + 0x200u) & 0xFFFu;
                *(uint32_t *)(dmem + d) = h0 << 16 | h1;
                *(uint32_t *)(dmem + ((d + 4u) & 0xFFFu)) = h2 << 16 | h3;
                r25 += 4; r24 += 8;
                if (RSP_SIGNED(r12) > 0) { r12 -= 1; continue; }
                r12 -= 1;
                r6 = 0x0A000000u;   /* lui del hueco de retardo, se salte o no */
                if (r24 == r13) break;
            }
            r8 = h0; r9 = h1; r10 = h2; r11 = h3;
            goto L_{a}_fin;
        }}
    }}
'''


# Bucle vectorial 0x1704 de B30: una fila de tesela 2bpp (con volteo, atributos
# y recorte) a 8 píxeles de un byte. En el ARM cada instrucción vectorial son 8
# carriles con flags; en C es un solo bucle de 8. Deja v1/v2/v5 (elemento 0),
# v3, v4, v6, v30, ACCL y los flags (VCC de VGE, VCO a cero) como el original.
# Solo si el código del bucle es exactamente el conocido (md5) y VCOH está a
# cero al entrar (el primer VNE lo leería). A10 (Game Boy sin color) lleva el
# mismo bucle en 0x16D4-0x1768: las mismas instrucciones salvo el destino
# absoluto de un j interno.
import hashlib
TILE_LOOPS = {'1704': ('1798', '367c7b68c1edf3c4565713afcf06af93'),
              '16D4': ('1768', '3b47702647596848907089ac9ebb22c9')}
FAST_1704 = '''L_1704:
    {   /* build_gbtower_ucode.py: bucle 0x1704 en C (fila de tesela 2bpp, 8 píxeles) */
        auto &V = rsp.vpu.r;
        if (!rsp.vpu.vcoh.u128[0] && !rsp.vpu.vcoh.u128[1]) {
            for (;;) {
                r20 = RSP_MEM_HU_LOAD(0XF80, r21);
                r22 = RSP_SUB32(r18, r19);
                if (RSP_SIGNED(r22) >= 0) { r9 = r20 & 0X7FE; goto L_1798; }
                r9 = RSP_ADD32((r20 & 0X7FE) ^ r15, 0X200);
                V[2].byte(0) = RSP_MEM_B(0, r9);
                V[2].byte(1) = RSP_MEM_B(1, r9);
                r8 = r20 & 0XB800;
                V[1].element(0) = (uint16_t)r8;
                V[5].element(0) = (uint16_t)r22;
                r8 = r20 & 0X4000;
                {
                    const uint32_t base = r24 & ~7u, index = r24 & 7u;
                    for (uint32_t n = 0; n < 8; n++) V[6].element(n) = RSP_MEM_B(0, base + ((index + n) & 15u)) << 8;
                }
                const bool flip = r8 != 0;
                const RSP::r128 &mask = flip ? V[26] : V[29], &cmp2 = flip ? V[25] : V[27], &cmp3 = flip ? V[24] : V[28];
                const uint16_t row = V[2].element(0), k7 = V[22].element(7), k6 = V[27].element(6), k5 = V[27].element(5);
                const uint16_t attr = V[1].element(0), clip = V[5].element(0);
                RSP::r128 v3, v4, v30, vcc;
                for (uint32_t n = 0; n < 8; n++) {
                    const uint16_t a = mask.element(n) & row;
                    v3.element(n) = a;
                    uint16_t o = a != mask.element(n) ? V[31].element(n) : k7;
                    if (a == cmp2.element(n)) o = k6;
                    if (a == cmp3.element(n)) o = k5;
                    o |= attr;
                    const bool in = (int16_t)V[21].element(n) >= (int16_t)clip;
                    v30.element(n) = in ? V[21].element(n) : clip;
                    v4.element(n) = in ? o : V[6].element(n);
                    vcc.element(n) = in ? 0xFFFFu : 0u;
                }
                V[3] = v3; V[4] = v4; V[30] = v30;
                rsp.vpu.accl = v4; rsp.vpu.vccl = vcc;
                rsp.vpu.vcch = RSP::zero; rsp.vpu.vcol = RSP::zero; rsp.vpu.vcoh = RSP::zero;
                r21 = RSP_ADD32(r21, 0X2) & 0X3E;
                r18 = RSP_ADD32(r18, 0X8);
                r22 = RSP_SUB32(r18, r19);
                r24 = RSP_ADD32(r24, 0X8);
                for (uint32_t n = 0; n < 8; n++) RSP_MEM_B(0, r24 - 8 + n) = (int8_t)(v4.element(n) >> 8);
                if (RSP_SIGNED(r22) >= 0) goto L_1798;
            }
        }
    }
'''


# Bucle de mezcla por color clave (A10 0x1964, A60 y B30 0x1994): cada 16
# bytes de una línea (r4) sustituyen a los de otra (r9) salvo donde valen lo
# que v31 (transparente). LQV, LQV, VNE, VMRG y SQV por bloque; en C, 8
# carriles. Deja v0, v1, v30, ACCL y los flags (VCC del VNE, VCO a cero) como
# el original. Solo con todo alineado a 16, r8 por delante de r4 y VCOH a cero
# al entrar; si no, el código original.
LOOP_MIX_MD5 = '854e700ce54208005b2f7f08392721be'
MIX_VMRG = '    rsp.VMRG<0>(rsp.vpu.r[0], rsp.vpu.r[0], rsp.vpu.r[1]);\n'
FAST_MIX = '''L_{a}:
    {{   /* build_gbtower_ucode.py: bucle 0x{a} en C (mezcla por color clave, 16 bytes) */
        auto &V = rsp.vpu.r;
        if (!(r4 & 15u) && !(r9 & 15u) && r8 > r4 && !((r8 - r4) & 15u) && r8 - r4 <= 0x1000u &&
            !rsp.vpu.vcoh.u128[0] && !rsp.vpu.vcoh.u128[1]) {{
            const RSP::r128 key = V[31];
            RSP::r128 a, b, out, v30, vcc;
            do {{
                for (uint32_t n = 0; n < 8; n++) {{ a.element(n) = RSP_MEM_HU_LOAD(2 * n, r4); b.element(n) = RSP_MEM_HU_LOAD(2 * n, r9); }}
                for (uint32_t n = 0; n < 8; n++) {{
                    const bool ne = a.element(n) != key.element(n);
                    out.element(n) = ne ? a.element(n) : b.element(n);
                    v30.element(n) = ne ? a.element(n) : key.element(n);
                    vcc.element(n) = ne ? 0xFFFFu : 0u;
                    RSP_MEM_H_STORE(2 * n, r9, out.element(n));
                }}
                r4 = RSP_ADD32(r4, 0X10);
                r9 = RSP_ADD32(r9, 0X10);
            }} while (r4 != r8);
            V[0] = out; V[1] = b; V[30] = v30;
            rsp.vpu.accl = out; rsp.vpu.vccl = vcc;
            rsp.vpu.vcch = RSP::zero; rsp.vpu.vcol = RSP::zero; rsp.vpu.vcoh = RSP::zero;
            goto L_{b};
        }}
    }}
'''


def native_mix(text):
    i = text.find(MIX_VMRG)
    if i < 0:
        return text, 0
    s = text.rfind('\nL_', 0, i) + 1
    e = text.find('\nL_', i) + 1
    a, b = text[s + 2:text.index(':', s)], text[e + 2:text.index(':', e)]
    region = text[s:e + len(f'L_{b}:\n')]
    code = ''.join(l + '\n' for l in region.split('\n')[:-1] if not l.startswith('    // ') and not l.startswith('        // '))
    if hashlib.md5(re.sub(r'L_[0-9A-F]{4}', 'L_X', code).encode()).hexdigest() != LOOP_MIX_MD5:
        return text, 0
    return text[:s] + FAST_MIX.format(a=a, b=b) + text[s + len(f'L_{a}:\n'):], 1


def native_1704(text):
    for start, (end, md5) in TILE_LOOPS.items():
        a = text.find(f'\nL_{start}:\n')
        b = text.find(f'\nL_{end}:\n')
        if a < 0 or b < a:
            continue
        region = text[a + 1:b + len(f'\nL_{end}:\n')]
        code = ''.join(l + '\n' for l in region.split('\n')[:-1] if not l.startswith('    // ') and not l.startswith('        // '))
        if hashlib.md5(code.encode()).hexdigest() != md5:
            continue
        fast_code = FAST_1704.replace('L_1704', f'L_{start}').replace('0x1704', f'0x{start}').replace('L_1798', f'L_{end}')
        return text[:a + 1] + fast_code + text[a + 1 + len(f'L_{start}:\n'):], 1
    return text, 0


def native_loops(text, name):
    n = 0
    for pattern, fast_code, marks in ((LOOP_1904, FAST_1904, ('RSP_MEM_HU_LOAD(0X800, r8)', 'RSP_MEM_H_STORE(0X1F8, r17, r8)')),
                                      (LOOP_15C4, FAST_15C4, ('RSP_MEM_HU_LOAD(0X100, r8)', 'RSP_MEM_H_STORE(0X200, r24, r8)'))):
        m = pattern.search(text)
        if not m:
            continue
        body = m.group('body')
        assert body.count('\n') < 60 and all(k in body for k in marks), (name, m.group('a'))
        a = m.group('a')
        text = text[:m.start()] + fast_code.replace('{a}', a).replace('{{', '{').replace('}}', '}') + body + f'L_{a}_fin:\n' + text[m.end():]
        n += 1
    text, vector = native_1704(text)
    n += vector
    text, mix = native_mix(text)
    n += mix
    assert n or name != 'gbTowerMainB30', name
    return text, n


MODULE = 0x14B5130   # JP (USA 0x15877A0)
UCODES = [(0x2BFA0, 0xA10), (0x2CA70, 0xB30), (0x2D660, 0xA60)]  # JP: USA -0x2D0  # (+offset en el módulo, tamaño)
for offset, size in UCODES:
    text = rom[MODULE + offset:MODULE + offset + size]
    assert text[:8] == bytes.fromhex('401A6000C800207C'), (hex(offset), text[:8].hex())
    name = f'gbTowerMain{size:X}'
    (out_dir / f'gbtower-s2-{size:X}.bin').write_bytes(text)
    toml = f'''# Generado por tools/build_gbtower_ucode.py: microcódigo del GB Tower de Stadium 2 (+0x{offset:X}).
text_offset = 0
text_size = 0x{size:X}
text_address = 0x04001000
rom_file_path = "gbtower-s2-{size:X}.bin"
output_file_path = "../full/gbtower/{name}.cpp"
output_function_name = "{name}"
'''
    (out_dir / f'gbtower-s2-{size:X}.toml').write_text(toml)
    exe = root / 'vendor-src' / 'N64Recomp' / 'build_s2' / 'RSPRecomp.exe'
    subprocess.run([str(exe), f'gbtower-s2-{size:X}.toml'], cwd=out_dir, check=True)
    # gbtower_rsp.cpp incluye los tres en una unidad y las cabeceras una sola
    # vez (rsp_vu_impl.hpp no tiene guarda).
    cpp = gen_dir / f'{name}.cpp'
    lines = cpp.read_text().splitlines(keepends=True)
    text, blocks = fast(''.join(l for l in lines if not l.startswith('#include "librecomp/')), name)
    text, loops = native_loops(text, name)
    cpp.write_text('/* tools/build_gbtower_ucode.py: registros en locales, sin rastro de PC ni '
                   f'watchdog ({blocks} bloques), {loops} bucles en C. */\n' + text)
    print(cpp, blocks, 'bloques,', loops, 'bucles en C')
