"""Validate old and current IZ2S card layouts using release manifests or SD ZIPs."""
from pathlib import Path
import json
import subprocess
import sys
import tempfile
import zipfile

project = Path(__file__).resolve().parents[1]
format_name = 'iz2sciv.sd.v1'
field = b'"format":"iz2sciv.sd.v1"'
marker_path = 'iz2s/iz2sciv-sd-manifest.json'
shared_markers = {
    'iz2s/addon/install.json': 'iz2s.addon-install.v1',
    'iz2s-setup-manifest.json': 'iz2s.stock-sd.v1',
}
program = r'''
#include "settings.h"
#include "install_layout.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    assert(argc==2);
    if (!strcmp(argv[1],"cache")) {
        assert(!strcmp(iz_install_root(),KAIHEN_APP_ROOT));
        assert(!rename("pending-sd","sdmc:"));
    }
    const char *root=iz_install_root();
    const char *entries[]={NULL,KAIHEN_APP_ROOT "/launcher.nro",IZ2S_APP_ROOT "/launcher.nro"};
    for (unsigned i=0;i<3;i++) {
        char actual[512];
        assert(iz_app_data_path(entries[i],"",actual,sizeof actual) && !strcmp(actual,root));
    }
    puts(root);
    if (!strcmp(argv[1],"cache")) {
        assert(!rename("replacement.json","sdmc:/iz2s/iz2sciv-sd-manifest.json"));
        assert(!strcmp(iz_install_root(),root));
    }
}
'''

def compile_test(work, candidate, cached):
    exe=work/f'check-{candidate}-{cached}'
    flags = (['-DIZ_BRERUN_TEST_INSTALL'] if candidate else []) + (['-D__SWITCH__'] if cached else [])
    subprocess.run(['cc','-std=gnu11','-O2','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections',
                    '-Isrc',*flags,work/'marker.c','src/settings.c','-Wl,--gc-sections','-o',exe],cwd=project,check=True)
    return exe

def release_markers(inputs):
    for name in inputs:
        path=Path(name)
        if path.suffix=='.zip':
            with zipfile.ZipFile(path) as sd:
                candidates=[n for n in sd.namelist() if n.lstrip('./') in (marker_path, *shared_markers)]
                assert candidates, path
                for name in candidates:
                    yield name.lstrip('./'), sd.read(name)
        else:
            data=path.read_bytes()
            names={value: name for name, value in {marker_path: format_name, **shared_markers}.items()}
            yield names[json.loads(data)['format']], data

good = [
    b'{'+field+b'}',
    b' \r\n\t{ "shadow" : {"format":false}, '+field+b',"x":[true,false,null,{},[],0,-0,2.50,1E-2,3e+1]} \t',
    br'{"for\u006dat":"iz2sciv\u002esd.v1", "quote":"\" { \\ \/ \b \f \n \r \t", "unicode":"\uD83D\uDE80"}',
    b'{"a":'+b'['*63+b'null'+b']'*63+b','+field+b'}',
    json.dumps({'кириллица':'🛰','format':format_name},ensure_ascii=False).encode(),
    b'{"content":"'+b'z'*110000+b'",'+field+b'}'
]
# Place every byte of a multibyte character and the escaped key at a block boundary.
for i in range(13):
    good.append(b'{"x":"'+b'x'*(4080+i)+'🔥'.encode()+br'", "for\u006dat":"iz2sciv.sd.v1"}')

bad = [
    b'', b'null', b'[]', b'{}', b'{"nested":{'+field+b'}}', b'{"text":"\\"format\\""}',
    b'{'+field+b',', b'{'+field+b'} trailing', b'{'+field+b'}\x00', b'{'+field+b'}{}',
    b'{'+field+b','+field+b'}', b'{'+field+br',"f\u006frmat":"wrong"}',
    b'{"format":"wrong",'+field+b'}', b'{"format":7}', b'{"format":"iz2sciv.sd.v1xx"}',
    b'{'+field+b',"x":[1,]}', b'{'+field+b',}', b'{'+field+b',"x":01}', b'{'+field+b',"x":-}',
    b'{'+field+b',"x":1.}', b'{'+field+b',"x":1e-}', b'{'+field+b',"x":NaN}', b'{'+field+b',"x":True}',
    b'{'+field+b',"x":{]}}', b'{'+field+b',"x":1 "y":2}', b'{'+field+b',"x":/* hi */true}',
    b'{'+field+br',"x":"\u0G12"}', b'{'+field+br',"x":"\q"}', b'{'+field+b',"x":"\n"}',
    b'{'+field+b',"x":"\xed\xa0\x80"}', b'{'+field+b',"x":"\xc0\x80"}', b'{'+field+b',"x":"\xf4\x90\x80\x80"}',
    b'{'+field+b',"x":"abc\xe2\x82"}', b'{'+field+b',"x":'+b'['*64+b'0'+b']'*64+b'}',
    b'{"padding":"'+b'z'*20000+b'",'+field+b',"last":'
]
modern = [(name, json.dumps({'format': value}).encode()) for name, value in shared_markers.items()]
for name, data in release_markers(sys.argv[1:]):
    doc=json.loads(data)
    assert doc.pop('format') == (format_name if name == marker_path else shared_markers[name])
    doc['format']=format_name if name == marker_path else shared_markers[name]
    variants=[data, json.dumps(doc,ensure_ascii=False).encode()]
    if name == marker_path:
        good.extend(variants)
    else:
        modern.extend((name, data) for data in variants)

with tempfile.TemporaryDirectory() as temp:
    work=Path(temp)
    (work/'marker.c').write_text(program)
    for candidate in (False,True):
        folder='nx2-brerun-test' if candidate else 'nx2-brerun'
        kai='sdmc:/switch/'+folder
        iz='sdmc:/iz2s/modules/'+folder
        exe=compile_test(work,candidate,False)
        card=work/f'card-{candidate}'
        marker=card/'sdmc:'/marker_path
        marker.parent.mkdir(parents=True)
        for data,expected in [(v,iz) for v in good]+[(v,kai) for v in bad]:
            marker.write_bytes(data)
            assert subprocess.check_output([exe,'read'],cwd=card,text=True).strip()==expected,(data[:48],expected)
            assert marker.read_bytes()==data
        assert [p for p in card.rglob('*') if p.is_file()]==[marker]
        for i, (name, data) in enumerate(modern):
            shared_card=work/f'shared-{candidate}-{i}'
            modern_marker=shared_card/'sdmc:'/name
            modern_marker.parent.mkdir(parents=True)
            modern_marker.write_bytes(data)
            def expect(expected):
                assert subprocess.check_output([exe,'read'],cwd=shared_card,text=True).strip()==expected
            expect(kai)

            stale=shared_card/'sdmc:'/marker_path
            stale.parent.mkdir(parents=True, exist_ok=True)
            stale.write_bytes(good[0])
            expect(kai)
            legacy_data=shared_card/iz
            contents=legacy_data/'contents'
            contents.mkdir(parents=True)
            expect(kai)
            modern_marker.write_bytes(data + b'garbage')
            expect(iz)
            modern_marker.write_bytes(data)

            settings=legacy_data/'library.cfg'
            settings.write_text('language=system\n')
            expect(iz)
            settings.unlink()
            settings=legacy_data/'.launch/layered.cfg.previous'
            settings.parent.mkdir()
            settings.write_text('slot=2\n')
            expect(iz)
            settings.unlink()
            save=contents/'0400486024DEC000/saves/direct/slot-1/account/progress'
            save.parent.mkdir(parents=True)
            save.write_bytes(b'old save')
            expect(iz)
            assert save.read_bytes() == b'old save' and modern_marker.read_bytes() == data

        cache_exe=compile_test(work,candidate,True)
        for valid in (False,True):
            root=work/f'cache-{candidate}-{valid}'
            paused=root/'pending-sd'/marker_path
            paused.parent.mkdir(parents=True)
            paused.write_bytes(good[0] if valid else bad[0])
            (root/'replacement.json').write_bytes(bad[0] if valid else good[0])
            assert subprocess.check_output([cache_exe,'cache'],cwd=root,text=True).strip()==(iz if valid else kai)
print(f'Validated {len(good)} legacy, {len(modern)} shared menu and {len(bad)} rejected manifests in both installations, including mount-time caching.')
