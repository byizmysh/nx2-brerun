"""Check the first visible frame and the settled viewport with the real scroll function."""
from pathlib import Path
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[1] / 'src/browser.c').read_text()
def section(start, end):
    a = source.index(start)
    return source[a:source.index(end, a)]

code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
enum { VIEW_LIBRARY, VIEW_FILES, DIALOG_NONE, DIALOG_OPTIONS };
typedef struct {
    size_t count, selected; int view, dialog;
    double scroll, scroll_from, scroll_to; uint64_t scroll_started;
} Browser;
''' + section('enum { WIDTH =', 'enum { BRAND_X') + section('static size_t game_rows(', '\n}') + '\n}\n' + section('static size_t grid_max(', 'static void draw_game_grid(') + section('static bool update_grid_scroll(', '\ntypedef struct') + r'''
int main(void) {
    const double height = GRID_BOTTOM - GRID_Y;
    Browser b = {.view=VIEW_LIBRARY, .dialog=DIALOG_NONE, .count=65};
    uint64_t now = 0;
    for (size_t i=0; i<b.count; ++i) {
        for (size_t j=0; j<b.count; ++j) {
            b.selected=i;
            update_grid_scroll(&b,now);
            now += 100000000;
            update_grid_scroll(&b,now);
            b.selected=j;
            const double before = b.scroll;
            bool moved = update_grid_scroll(&b,++now);
            const double top = (j/GAME_COLUMNS)*TILE_STRIDE;
            assert((b.scroll != before) == moved);
            if (top >= before && top + TILE_HEIGHT <= before + height) assert(!moved);
            assert(b.scroll <= top + TILE_ART_Y + TILE_ART_HEIGHT - 64);
            assert(b.scroll + height >= top + TILE_ART_Y + 64);
            now += 90000000;
            update_grid_scroll(&b,now);
            assert(b.scroll == b.scroll_to && b.scroll <= top && top+TILE_HEIGHT <= b.scroll+height);
            assert(b.scroll >= 0 && b.scroll <= grid_max(&b));
        }
    }
    // Reverse directions before the previous motion completes, then shrink and leave the library.
    b.selected=0; update_grid_scroll(&b,++now);
    b.selected=52; update_grid_scroll(&b,++now);
    assert(b.scroll + height >= 13*TILE_STRIDE + TILE_ART_Y + 64);
    b.selected=3; update_grid_scroll(&b,++now);
    assert(b.scroll <= TILE_ART_Y + TILE_ART_HEIGHT - 64);
    b.count=1; b.selected=0; update_grid_scroll(&b,++now); assert(b.scroll==0);
    b.view=VIEW_FILES; update_grid_scroll(&b,++now); assert(b.scroll==0 && b.scroll_to==0);
}
'''
with tempfile.TemporaryDirectory() as work:
    exe = Path(work) / 'focus'
    subprocess.run(['cc','-Wall','-Werror','-std=c17','-xc','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print('4,225 focus transitions revealed the selected artwork on the first frame and kept already-visible rows stationary.')
