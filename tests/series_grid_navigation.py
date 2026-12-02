"""Exercise the same time-based repeat used by the Switch controller loop."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
code = r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
typedef uint64_t u64;
typedef struct { int x,y; } HidAnalogStickState;
enum { HidNpadButton_Left=1, HidNpadButton_Right=2, HidNpadButton_Up=4, HidNpadButton_Down=8,
       HidNpadButton_AnyLeft=1|16|256, HidNpadButton_AnyRight=2|32|512,
       HidNpadButton_AnyUp=4|64|1024, HidNpadButton_AnyDown=8|128|2048, action=1<<18 };
#include "grid_navigation.h"
#define GAME_COLUMNS 4
typedef struct { size_t count, selected, library_column; struct { char path[512]; } launch_focus; } Browser;
static size_t game_rows(size_t count) {return (count+GAME_COLUMNS-1)/GAME_COLUMNS;}
static void select_entry(Browser *b,size_t i) {b->selected=i;}
#include "move.inc"
int main(void) {
    const HidAnalogStickState neutral={0};
    const HidAnalogStickState edge[]={{-32768,0},{32767,0},{0,32767},{0,-32768}};
    for (unsigned kind=0;kind<5;++kind) for (unsigned i=0;i<4;++i) {
        u64 d=1u<<i,held=kind==0?d:kind==3?d<<4:kind==4?d<<8:0;
        HidAnalogStickState l=kind==1?edge[i]:neutral,r=kind==2?edge[i]:neutral;
        NavigationRepeat seq={0}; unsigned moved=0;
        for (unsigned ms=0;ms<=700;ms+=10) {
            u64 key=navigation_buttons(&seq,true,15,held,ms==0?held:0,l,r,(u64)ms*1000000);
            if (key) {assert(key==d);++moved;}
        }
        assert(moved==7);
        assert(!navigation_buttons(&seq,true,15,0,0,neutral,neutral,800000000));
        assert(navigation_buttons(&seq,true,15,held,held,l,r,801000000)==d);
    }
    NavigationRepeat seq={0};
    // Both sticks engage earlier, reject small offsets at rest and stop
    // repeating as soon as the stick is released below the hysteresis band.
    for (unsigned side=0;side<2;++side) {
        HidAnalogStickState sticks[2]={{0},{0}};
        sticks[side].x=13199;
        assert(!navigation_buttons(&seq,true,15,0,0,sticks[0],sticks[1],0));
        sticks[side].x=13200;
        assert(navigation_buttons(&seq,true,15,0,0,sticks[0],sticks[1],0)==2);
        sticks[side].x=10500;
        assert(!navigation_buttons(&seq,true,15,0,0,sticks[0],sticks[1],209999999));
        assert(navigation_buttons(&seq,true,15,0,0,sticks[0],sticks[1],210000000)==2);
        assert(!navigation_buttons(&seq,true,15,0,0,sticks[0],sticks[1],294999999));
        assert(navigation_buttons(&seq,true,15,0,0,sticks[0],sticks[1],295000000)==2);
        sticks[side].x=9999;
        assert(!navigation_buttons(&seq,true,15,0,0,sticks[0],sticks[1],500000000));
    }
    // A quick digital tap and a late poll each deliver just one step.
    assert(navigation_buttons(&seq,true,15,2,2,neutral,neutral,0)==2);
    assert(!navigation_buttons(&seq,true,15,0,0,neutral,neutral,85000000));
    assert(!navigation_buttons(&seq,true,15,0,0,neutral,neutral,210000000));
    assert(navigation_buttons(&seq,true,15,2,2,neutral,neutral,220000000)==2);
    assert(navigation_buttons(&seq,true,15,2,0,neutral,neutral,990000000)==2);
    assert(!navigation_buttons(&seq,true,15,2,0,neutral,neutral,990000001));
    seq=(NavigationRepeat){0};
    assert(navigation_buttons(&seq,true,15,2,2,neutral,neutral,0)==2);
    assert(navigation_buttons(&seq,true,15,1,1,neutral,neutral,50000000)==1);
    assert(navigation_buttons(&seq,true,15,action|1,action,neutral,neutral,70000000)==action);
    assert(!navigation_buttons(&seq,true,15,1,0,neutral,neutral,900000000));
    assert(!navigation_buttons(&seq,true,15,0,0,neutral,neutral,910000000));
    assert(!navigation_buttons(&seq,true,15,0,0,(HidAnalogStickState){3000,3500},neutral,920000000));
    assert(navigation_buttons(&seq,true,15,0,0,(HidAnalogStickState){22000,18000},neutral,950000000)==2);
    assert(!navigation_buttons(&seq,true,15,0,0,(HidAnalogStickState){18000,20000},neutral,980000000));
    assert(!navigation_buttons(&seq,false,0,action,action,neutral,neutral,990000000));
    Browser b={.count=11};
    for(unsigned i=0;i<25;++i) move_game(&b,1,0);
    assert(b.selected==10 && b.library_column==2);
    move_game(&b,0,-1);assert(b.selected==6);
    move_game(&b,0,-1);assert(b.selected==2);
    for(unsigned i=0;i<25;++i) move_game(&b,-1,0);
    assert(!b.selected);move_game(&b,0,1);assert(b.selected==4);
}
'''
source=(repo/'src/browser.c').read_text()
with tempfile.TemporaryDirectory() as work:
    build=Path(work)
    (build/'move.inc').write_text(source[source.index('static void move_game('):source.index('static u64 menu_buttons(')])
    exe=build/'test'
    subprocess.run(['cc','-Wall','-Wextra','-Werror','-std=c17','-I'+str(build),'-I'+str(repo/'src'),'-xc','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print('Held D-pad and both sticks: four directions, initial press, continuous repeat, direction change, neutral, diagonal, menu handoff and row boundaries passed.')
