"""Route program changes only on the game's application-functions object."""
from pathlib import Path
import tempfile, subprocess

root = Path(__file__).resolve().parents[1]
ipc = (root/'src/language_ipc.inc').read_text().split('static void language_reply(')[0]
with tempfile.TemporaryDirectory() as work:
    test = Path(work)/'test.c'
    test.write_text(r'''
#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef struct { u32 data[4]; } CmifDomainInHeader, CmifInHeader;
typedef struct { struct {u32 *data_words;} data; struct {u32 num_data_words;} meta; } HipcParsedRequest;
enum {CmifCommandType_Request=4, CmifCommandType_Control, CmifCommandType_RequestWithContext,
      CmifCommandType_ControlWithContext, CmifDomainRequestType_SendMessage=1, CmifDomainRequestType_Close=2};
static u32 words=12, applet_sdk=5, applet_proxy=3, iz_game_language_index;
static u64 iz_game_language_override;
static char iz_game_display_version[16];
#define nx2_log(...) ((void)0)
static u32 rd32(const void *p){u32 v; memcpy(&v,p,4); return v;}
static HipcParsedRequest hipcParseRequest(u8 *m) {
    return (HipcParsedRequest){{(u32 *)(m+16)}, {words}};
}
''' + ipc + r'''
int main(void){
    u8 m[256] = {0};
    m[16]=1; m[18]=32; m[20]=8;
    language_functions=8;
    #define request(handle, type, cmd) language_request(m,m+32,handle,type,cmd,"appletOE").call
    assert(request(5,4,120)==AppletSwitchProgram && request(5,6,120)==AppletSwitchProgram);
    assert(request(4,4,120)==LanguageNone && request(5,5,120)==LanguageNone);
    assert(request(5,4,121)==LanguageNone);
    m[20]=9; assert(request(5,4,120)==LanguageNone);
    m[20]=8; words=11; assert(request(5,4,120)==LanguageNone);
    words=12; m[18]=16; assert(request(5,4,120)==LanguageNone);
    m[20]=3; assert(request(5,4,20)==LanguageFunctions);
    m[20]=8; iz_game_language_override=1; assert(request(5,4,21)==LanguageApplet);
    iz_game_display_version[0]='1'; assert(request(5,4,23)==AppletDisplayVersion);
    m[16]=2; assert(request(5,4,120)==LanguageNone && !language_functions);
}
''')
    subprocess.run(['cc','-std=c11','-Werror',test,'-o',test.with_suffix('')],check=True)
    subprocess.run([test.with_suffix('')],check=True)
print('Direct applet request routing and language selection passed.')
