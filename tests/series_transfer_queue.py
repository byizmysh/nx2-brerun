"""Check queue estimates, read-only NUP checks and real browser retry behavior."""
import ast
import subprocess
import tempfile
from pathlib import Path

repo = Path(__file__).resolve().parents[1]
source = r'''
#include "transfer_summary.h"
#include <assert.h>
int main(void) {
    unsigned frames=0;
    uint64_t last=0, shown=0;
    for (uint64_t ms=1;ms<=1000;++ms) {
        if (br_progress_due(true,ms-last,shown,ms,2000,false)) {
            ++frames;last=ms;shown=ms;
        }
    }
    assert(frames==8 && shown==1000);
    assert(br_progress_due(true,1,999,1000,1000,false));
    assert(!br_progress_due(true,5000,0,0,100,false));
    assert(br_progress_due(true,125,200,200,300,true));
    assert(!br_progress_due(false,500,101,102,1000,true));
    assert(!br_progress_due(false,499,101,110,1000,false));
    assert(br_progress_due(false,500,101,110,1000,false));
    assert(!br_progress_due(false,500,1,2,0,false));
    char path[512];
    IzTransferQueue q = {.count = 3, .items = {
        {"One.nup",100,IZ_QUEUE_SAVED,IZ_TRANSFER_DONE},
        {"Two .NUP",200,IZ_QUEUE_RECEIVING,IZ_TRANSFER_RECEIVING},
        {"Three.xci",300,IZ_QUEUE_WAITING,IZ_TRANSFER_READY}}};
    BrQueueSummary s=br_queue_summary(&q,50,101);
    assert(s.done==1 && s.active==2 && s.bytes==150 && s.total==600 && s.eta==5);
    assert(!br_received_nup(&q,"One.nup",path));
    q.items[1].state=IZ_QUEUE_PAUSED;
    assert(br_queue_summary(&q,50,101).eta==UINT64_MAX);
    q.items[1].state=IZ_QUEUE_SAVED;
    q.items[1].result=IZ_TRANSFER_SPLIT;
    q.items[2].state=IZ_QUEUE_FAILED;
    q.items[2].result=IZ_TRANSFER_NO_SPACE;
    s=br_queue_summary(&q,0,0);
    assert(s.done==2 && s.failed==1 && s.bytes==300 && s.eta==UINT64_MAX);
    assert(!strcmp(br_queue_label(q.items+2),"SD card full"));
    assert(br_received_nup(&q,"One.nup",path) && !strcmp(path,"sdmc:/Games/One.nup"));
    assert(br_received_nup(&q,"Two .NUP",path) && !strcmp(path,"sdmc:/Games/Two/001"));
    assert(!br_received_nup(&q,"Three.xci",path));
    assert(!br_received_nup(&q,"../One.nup",path));
    // A different-size retry has a separate row. Never check the wrong file.
    strcpy(q.items[2].name,"One.nup");
    assert(!br_received_nup(&q,"One.nup",path));
    q.items[2].state=IZ_QUEUE_SAVED;
    q.items[2].result=IZ_TRANSFER_SPLIT;
    assert(!br_received_nup(&q,"One.nup",path));
    q.count=2;
    q.items[0].state=IZ_QUEUE_FAILED;
    assert(!br_received_nup(&q,"One.nup",path));
}
'''
with tempfile.TemporaryDirectory() as temp:
    exe = Path(temp) / "check"
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Werror", "-fsanitize=address,undefined",
                    "-no-pie", "-Isrc", "-xc", "-", "-o", exe], cwd=repo, text=True, input=source, check=True)
    subprocess.run([exe], check=True, timeout=5)

page = ''.join(ast.literal_eval(x.strip().rstrip(';')) for x in
               (repo / "src/transfer_page.inc").read_text().splitlines() if x.lstrip().startswith('"'))
script = page.split("<script>")[1].split("</script>")[0]
mock = '''
const assert=require("node:assert/strict");
const nodes={};
const node=()=>({textContent:"",append(){},replaceChildren(){},reportValidity(){return true}});
const document={getElementById(id){return nodes[id]??=node()},createElement:node};
let announces=0, sends=[], fail=true;
async function fetch(path,opts){
 if(path==="/queue")announces++;
 return {ok:true,json:async()=>path==="/config"?{mods:false,directory:"SD:/Games"}:{offset:0}};
}
class XMLHttpRequest{
 constructor(){this.upload={}}
 open(){}
 setRequestHeader(key,value){if(key==="X-BrewRun-Name")this.name=value}
 send(body){
  sends.push(this.name);
  this.upload.onprogress({loaded:body.size});
  if(this.name==="Two.nsp"&&fail){fail=false;this.onerror();return}
  this.status=201;this.responseText="Saved";this.onload();
 }
}
'''
test = '''
(async()=>{
 await ready;
 n.files=["One.nsp","Two.nsp","Three.xci"].map(name=>Object.assign(new Blob(["1234567890123456"]),{name}));
 await run();
 assert.deepEqual(sends,["One.nsp","Two.nsp"]);
 assert(jobs[0].done && jobs[1].failed && !jobs[2].done);
 assert(nodes.summary.textContent.includes("1 of 3"));
 await jobs[1].button.onclick();
 assert(jobs[1].done && !jobs[2].done);
 await run();
 assert.deepEqual(sends,["One.nsp","Two.nsp","Two.nsp","Three.xci"]);
 assert.equal(announces,1);
 assert(nodes.summary.textContent.includes("100%")&&b.disabled);
 n.onchange();
 assert(!b.disabled&&!jobs.length);
 console.log("PASS queue ETA, NUP check paths, interrupted upload, retry by file and no duplicate sends");
})().catch(err=>{console.error(err);process.exitCode=1});
'''
subprocess.run(["node"], input=mock + script + test, text=True, check=True, timeout=10)
