"""Live readiness must never promote protocol 14 to a file/path grant."""
from pathlib import Path
import subprocess, tempfile

with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'readiness'
    subprocess.run(['cc','-std=gnu11','-Wall','-Werror','-I',str(Path(__file__).resolve().parents[1]/'src'),'-x','c','-','-o',exe], input=r'''
#include "launch_readiness.h"
#include <assert.h>
#include <string.h>
int main(void) {
    LfsSupport s={0};
    IzPathHost grant={77,14};
    assert(!br_route_issue(&s,true,false,true));
    assert(strstr(br_route_issue(&s,true,true,false),"Donor"));
    assert(strstr(br_route_issue(&s,false,true,false),"Diagnostics"));
    s.answered=1; s.protocol=14;
    assert(strstr(br_route_issue(&s,false,true,false),"unavailable"));
    s.usable=1;
    assert(!br_route_issue(&s,false,true,false));
    assert(strstr(br_route_issue(&s,false,true,true),"unknown"));
    s.ready_host_pid=77;
    br_accept_host(&s,&grant,s);
    assert(!br_route_issue(&s,false,true,true));
    s.ready_host_pid=78;
    br_accept_host(&s,&grant,s);
    assert(!grant.pid && !s.confirmed_paths && strstr(br_route_issue(&s,false,true,true),"check"));
    s.ready_host_pid=77; s.confirmed_paths=true;
    br_accept_host(&s,&grant,s);
    assert(!s.confirmed_paths);
    grant=(IzPathHost){77,14}; s.protocol=13;
    br_accept_host(&s,&grant,s);
    assert(!grant.pid && !br_route_issue(&s,false,true,false));
    assert(strstr(br_route_issue(&s,false,true,true),"microSD"));
}
''',text=True,check=True)
    subprocess.run([exe],check=True)
