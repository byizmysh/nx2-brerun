#!/usr/bin/env python3
"""Exercise the actual bounded PNG/JPEG and folder tile reader on local fixtures."""
from pathlib import Path
import tempfile, os, subprocess
from PIL import Image

repo=Path(__file__).resolve().parents[1]
src=repo/'src'
stb=os.environ.get('IZ2S_STB_INCLUDE',repo.parents[2]/'modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor')
case=r'''
#include "folder_art.h"
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
int main(void) {
    char stem[48], bad[64];
    assert(br_folder_stem(stem,"A/B") && !strcmp(stem,"A_B"));
    assert(br_folder_stem(stem,":\\*?\"<>|. ") && !strcmp(stem,"__________"));
    memset(bad,'A',63); bad[63]=0;
    assert(!br_folder_stem(stem,bad) && !br_folder_stem(stem,"") && !br_folder_stem(stem,"\x01"));
    assert(!br_folder_stem(stem,"\xc2"));
    Cover image={0};
    assert(!br_focus_read("cards",0,&image));
    assert(!br_focus_read("alias",1,&image));
    for (unsigned i=2;i<=7;++i) assert(!br_focus_read("cards",i,&image));
    assert(!image.pixels && br_focus_read("cards",1,&image));
    assert(image.width==960 && image.height==300 && image.pixels[0]==198);
    assert(br_focus_read("cards",0xABCDEF,&image));
    assert(image.width==640 && image.height==360);
    cover_clear(&image);
    const char *invalid[]={"broken","colorless","huge","tall","long","link","../outside","absent","directory"};
    for (unsigned i=0;i<sizeof invalid/sizeof *invalid;++i) {
        assert(!br_folder_read("cards",BR_ALL,invalid[i],&image));
        assert(!image.pixels);
    }
    assert(!br_folder_read("alias",BR_ALL,"A/B",&image));
    assert(!br_folder_read("other",BR_ALL,"A/B",&image));
    assert(br_folder_read("cards",BR_ALL,"A/B",&image));
    assert(image.width==72 && image.height==72 && !image.pixels[3]);
    const unsigned center=(36*72+36)*4;
    assert(image.pixels[center]==226 && image.pixels[center+3]==128);
    assert(!br_folder_read("cards",BR_ALL,"broken",&image) && image.pixels[center]==226);
    assert(br_folder_read("cards",BR_ALL,"Games Ω",&image) && image.pixels[center+1]>200);
    assert(!br_folder_read("cards",BR_SEARCH,"A/B",&image));
    assert(!br_folder_read("cards",999,"A/B",&image));
    assert(br_folder_read("cards",BR_FAVORITES,"A/B",&image) && image.pixels[center+2]>210);
    assert(br_folder_read("cards",BR_SWITCH1,"A/B",&image) && image.pixels[center]==226);
    assert(br_folder_read("cards",BR_SWITCH2,"A/B",&image) && image.pixels[center]==226);
    assert(!unlink("cards/folders/favorites/A_B.png"));
    assert(br_folder_read("cards",BR_FAVORITES,"A/B",&image) && image.pixels[center]>235);
    assert(!unlink("cards/folders/favorites/A_B.jpg"));
    assert(br_folder_read("cards",BR_FAVORITES,"A/B",&image) && image.pixels[center]==226);
    assert(!unlink("cards/folders/A_B.png"));
    assert(br_folder_read("cards",BR_ALL,"A/B",&image) && image.pixels[center+1]>200);
    assert(br_folder_read("cards",BR_ALL,"tiny",&image) && image.pixels[center+3]==255);
    cover_clear(&image);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp)
    d=p/'cards/folders'
    d.mkdir(parents=True)
    a=p/'cards/banners'
    a.mkdir()
    (a/'0000000000000001.jpg').write_bytes(b'truncated')
    Image.new('RGB',(960,300),(198,12,11)).save(a/'0000000000000001.png')
    Image.new('RGB',(640,360)).save(a/'0000000000ABCDEF.jpg')
    (a/'0000000000000002.jpg').symlink_to(a/'0000000000000001.png')
    for i,size in enumerate([(300,600),(128,64),(2049,800),(1000,180)],3):
        Image.new('RGB',size).save(a/f'{i:016X}.png')
    (p/'alias').symlink_to(p/'cards')
    (p/'other').mkdir()
    (p/'other/folders').symlink_to(d)
    (d/'directory.png').mkdir()
    Image.new('RGBA',(256,256),(226,100,50,128)).save(d/'A_B.png')
    Image.new('RGBA',(96,96),(20,30,40,0)).save(d/'colorless.png')
    Image.new('RGB',(2049,2049)).save(d/'huge.png')
    Image.new('RGB',(1023,1024)).save(d/'tall.png')
    Image.new('RGB',(1,1)).save(d/'tiny.png')
    Image.new('RGB',(800,800),(9,232,99)).save(d/'A_B.jpg')
    fav=d/'favorites'
    fav.mkdir()
    Image.new('RGB',(128,128),(40,30,224)).save(fav/'A_B.png')
    Image.new('RGB',(220,220),(248,172,26)).save(fav/'A_B.jpg')
    (d/'switch1').symlink_to(fav)
    (d/'switch2').mkdir()
    (d/'switch2/A_B.png').write_bytes(b'broken')
    (d/'switch2/A_B.jpg').symlink_to(fav/'A_B.jpg')
    (d/'Games Ω.jpg').write_bytes((d/'A_B.jpg').read_bytes())
    (d/'Games Ω.png').write_bytes(b'broken')
    (d/'broken.png').write_bytes((d/'A_B.png').read_bytes()[:32])
    (p/'cards/outside.png').write_bytes((d/'A_B.png').read_bytes())
    (d/'link.png').symlink_to(p/'cards/outside.png')
    (d/'long.png').write_bytes((d/'A_B.png').read_bytes()+bytes(1<<20))
    (p/'test.c').write_text(case)
    subprocess.run(['cc','-std=gnu11','-g','-O1','-ffunction-sections','-Wl,--gc-sections',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie','-I',src,'-isystem',stb,
        'test.c',src/'library_cards.c',src/'cover.c',src/'folder_art.c','-lm','-o','test'],cwd=p,check=True)
    subprocess.run([p/'test'],cwd=p,check=True,timeout=12)
print('Folder artwork passed with ASan and UBSan, including FAT names, transparent edges, square dimensions, bounds, symlinks, PNG priority and JPEG fallback.')
