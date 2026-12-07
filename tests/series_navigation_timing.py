"""Exercise the test-only aggregate without an SD write during navigation."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#define IZ_NUP_VERSION "fixture"
static bool iz_app_data_path(const char *self, const char *leaf, char *out, size_t cap) {
    assert(strcmp(self,"test")==0);
    return snprintf(out,cap,"%s",leaf)>0;
}
#include "library_performance.h"
int main(void) {
    IzNavigationTimes t = {0};
    iz_navigation_report(&t,"test"); assert(access("card-navigation.txt",F_OK)!=0);
    iz_navigation_sample(&t,0,5000000,8000000,18000000,33000000);
    iz_navigation_sample(&t,100,8000100,12000100,32000100,125000100);
    assert(access("card-navigation.txt",F_OK)!=0);
    iz_frame_sample(&t.controller_poll,7000000);
    t.superseded=2; t.undrawn=1;
    iz_navigation_report(&t,"test");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as work:
    scratch = Path(work)
    exe=scratch/'timing'
    subprocess.run(['cc','-std=c17','-Wall','-Werror','-DIZ_BRERUN_TEST_INSTALL','-I'+str(repo/'src'),'-xc','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],cwd=scratch,check=True)
    report=(scratch/'card-navigation.txt').read_text().splitlines()
    assert len(report)==9 and report[0]=='BreRun fixture' and report[5]=='input_to_framebuffer_end 2 79000 125000 1 1 1'
    assert report[6:] == ['active_controller_poll_interval 1 7000 7000 0 0 0','navigation_inputs_superseded 2','navigation_inputs_undrawn 1']
    assert report[2]=='before_draw 2 6500 8000 0 0 0' and report[3]=='draw 2 15000 20000 0 0 0'
print('Test-only card timing counted navigation frames and wrote one aggregate on exit.')
