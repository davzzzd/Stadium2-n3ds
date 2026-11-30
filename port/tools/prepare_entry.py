"""Prepare and verify the isolated entry recompile from authentic ROM words."""
import hashlib,json,pathlib,re,runpy,sys
root=pathlib.Path(__file__).resolve().parents[2]
port=root/'port'
if '--verify-output' not in sys.argv:
    runpy.run_path(str(port/'tools/generate_game.py'))
rom=(root/'Pokemon Stadium 2 (USA).z64').read_bytes()
assert hashlib.md5(rom).hexdigest()=='1561c75d11cedf356a8ddb1a4a5f9d5d'
asm=(root/'pokestadiumgs/asm/us/entry.s').read_text()
rows=[(int(a,16),int(v,16),int(w,16)) for a,v,w in
      re.findall(r'/\*\s+([0-9A-F]{6})\s+([0-9A-F]{8})\s+([0-9A-F]{8})\s+\*/',asm)]
# Stop after the real jr t2 and its delay slot; do not recompile alignment padding.
jump=next(i for i,(_,_,w) in enumerate(rows) if w==0x01400008)
rows=rows[:jump+2]
assert rows[0][:2]==(0x1000,0x80000400) and len(rows)==14
for i,(offset,address,word) in enumerate(rows):
    assert offset==0x1000+4*i and address==0x80000400+4*i
    assert rom[offset:offset+4]==word.to_bytes(4,'big')
provenance=json.loads((port/'vendor/N64Recomp/provenance.json').read_text())
for name,digest in provenance['files'].items():
    assert hashlib.sha256((port/'vendor/N64Recomp'/name).read_bytes()).hexdigest()==digest, name
if '--verify-output' in sys.argv:
    log=(port/'build/recompile-entry.log').read_text()
    assert not re.search(r'\[Warn\]|Failed|Unhandled',log),log
    generated=(port/'generated-entry/funcs_0.c').read_text()
    assert generated.count('RECOMP_FUNC void ')==1
    assert 'recomp_unhandled_' not in generated
    manifest=dict(rom_md5=hashlib.md5(rom).hexdigest(),entry_bytes=len(rows)*4,
        entry_rom_sha256=hashlib.sha256(rom[0x1000:0x1038]).hexdigest(),
        generated_sha256=hashlib.sha256((port/'generated-entry/funcs_0.c').read_bytes()).hexdigest(),
        recompiler=provenance,stop_before='Main / 0x80001530')
    (port/'build/entry-provenance.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print('PASS: authentic entry bytes, pinned tool, one function, no translation warnings')
else:
    (port/'recomp/entry.symbols.toml').write_text(
        '# Generated from verified entry.s instruction boundaries.\n'
        '[[section]]\nname = ".entry"\nrom = 0x1000\nvram = 0x80000400\nsize = 0x38\n'
        '[[section.functions]]\nname = "func_80000400"\nvram = 0x80000400\nsize = 0x38\n')
    print('Prepared 14 verified MIPS instructions for recompilation')