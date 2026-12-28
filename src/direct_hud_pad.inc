// SPDX-License-Identifier: GPL-2.0-only
// Direct releases its HID session before the game's SDK starts. Use the
// game SDK for touch and controller samples. Never open a second HID session.
#include "overlay_shortcut.h"
#include "menu_keys.h"
#include "direct_ips.h"
enum { BR_PLUS_MINUS=BR_CHORD_MASK, BR_A=1, BR_B=2, BR_Y=8, BR_L=1<<12, BR_U=1<<13, BR_R=1<<14, BR_D=1<<15 };
enum { BR_VISIBILITY, BR_VIDEO, BR_SETTINGS, BR_MEASURE, BR_PATCHES, BR_RESUME, BR_ROWS,
       BR_DEFAULTS, BR_BACK, BR_SELECT,
       BR_MODE_ROW, BR_OPACITY, BR_POSITION, BR_LAYOUT, BR_MEMORY, BR_SETTINGS_BACK,
       BR_CAP, BR_CONSOLE, BR_RETURN, BR_START_TEST, BR_TEST_BACK, BR_END };
enum BrMenuPage { BR_HOME_PAGE, BR_GRAPHICS_PAGE, BR_VIEW_PAGE, BR_TEST_PAGE, BR_PATCH_PAGE };
enum { BR_ROW_Y=BR_MENU_TOP, BR_STEP=BR_MENU_STEP };
static const unsigned br_caps[]={0,30,40,60,90,120};
typedef struct {
    unsigned mode, corner, row, opacity, console;
    int w,h;
    unsigned cap, patch_offset;
    enum BrMenuPage page;
    bool open, hidden, sidebar, graphics, can_blend, can_mode;
} BrMenu;

enum { BR_PATCH_PAGE_SIZE=6 };
static unsigned br_patch_visible(const BrMenu *m) {
    unsigned n=(unsigned)iz_ips_count();
    if(m->patch_offset>=n) return 0;
    n-=m->patch_offset;
    return n>BR_PATCH_PAGE_SIZE?BR_PATCH_PAGE_SIZE:n;
}
static unsigned br_resume(void) { return iz_ips_count()?BR_RESUME:BR_PATCHES; }
static unsigned br_first(const BrMenu *m) {
    if(m->page==BR_TEST_PAGE) return BR_START_TEST;
    if(m->page==BR_PATCH_PAGE) return BR_END;
    return m->page==BR_GRAPHICS_PAGE?BR_CAP:m->page==BR_VIEW_PAGE?BR_MODE_ROW:BR_VISIBILITY;
}
static unsigned br_count(const BrMenu *m) {
    if(m->page==BR_PATCH_PAGE) return br_patch_visible(m)+1+(iz_ips_count()>BR_PATCH_PAGE_SIZE);
    if (m->page==BR_TEST_PAGE) return 2;
    return m->page==BR_GRAPHICS_PAGE?BR_START_TEST-BR_CAP:m->page==BR_VIEW_PAGE?BR_CAP-BR_MODE_ROW:br_resume()+1;
}
static void br_back(BrMenu *m) {
    if (m->page==BR_HOME_PAGE) m->open=false;
    else {
        m->row=m->page==BR_TEST_PAGE?BR_MEASURE:m->page==BR_GRAPHICS_PAGE?BR_VIDEO:m->page==BR_PATCH_PAGE?BR_PATCHES:BR_SETTINGS;
        m->page=BR_HOME_PAGE;
    }
}
static struct {
    unsigned lock, owner, limit_target;
    uint64_t heartbeat, previous[9];
    bool releasing[9];
    uint64_t held[9];
    int x,y,w,h,view_w,view_h;
    int touch_row,touch_x,touch_y;
    bool touching, ready, cancelled;
    BrMenu state;
} br_keys;

// Only change the answers seen by the game. System clocks and the physical
// output remain under OS control. Real notifications always go first.
static int (*br_real_operation)(void), (*br_real_performance)(void);
static uint8_t (*br_real_pop)(uint32_t *);
static unsigned br_console_mode,br_pending;
static int br_operation(void) {
    unsigned mode=__atomic_load_n(&br_console_mode,__ATOMIC_ACQUIRE);
    if (mode && !iz_hud_dynamic) return mode==2;
    const int actual=br_real_operation();
    if ((unsigned)actual<2) __atomic_store_n(&iz_hud_display_mode,1u+actual,__ATOMIC_RELEASE);
    return mode ? (int)(mode==2) : actual;
}
static int br_performance(void) {
    unsigned mode=__atomic_load_n(&br_console_mode,__ATOMIC_ACQUIRE);
    return mode ? mode==2 : br_real_performance();
}
static uint8_t br_pop(uint32_t *msg) {
    uint8_t ok=br_real_pop(msg);
    if (ok || !msg) return ok;
    unsigned pending=__atomic_load_n(&br_pending,__ATOMIC_ACQUIRE);
    while (pending) {
        const unsigned bit=pending&1?1:2;
        if (__atomic_compare_exchange_n(&br_pending,&pending,pending^bit,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            *msg=bit==1?30:31;
            return 1;
        }
    }
    return 0;
}
static void br_mode_request(unsigned next) {
    if (next==__atomic_exchange_n(&br_console_mode,next,__ATOMIC_ACQ_REL)) return;
    if (br_real_pop) __atomic_store_n(&br_pending,3,__ATOMIC_RELEASE);
}

static bool br_input_active(uint64_t now) {
    return br_keys.heartbeat && now>=br_keys.heartbeat && now-br_keys.heartbeat<UINT64_C(1500000000);
}

// A lost presentation surface must not leave the controls captured.
static BrMenu br_menu_frame(uint64_t now,bool available,int width,int height,bool can_blend) {
    if (__atomic_exchange_n(&br_keys.lock,1,__ATOMIC_ACQUIRE)) return (BrMenu){0};
    if (!br_keys.state.mode) {
        br_keys.state.mode=iz_game_hud_mode;
        br_keys.state.hidden=!iz_hud_visible;
        br_keys.state.opacity=75;
        br_keys.state.cap=iz_hud_initial_cap;
        br_keys.state.sidebar=iz_hud_sidebar;
    }
    const unsigned target=__atomic_load_n(&iz_hud_target,__ATOMIC_ACQUIRE);
    if (target && br_keys.limit_target!=target) {
        br_keys.limit_target=target;
        br_keys.state.cap=target-1;
    }
    br_keys.state.can_blend=can_blend;
    br_keys.state.can_mode=br_real_operation || br_real_performance;
    br_keys.view_w=width; br_keys.view_h=height;
    br_keys.w=br_keys.state.sidebar?br_fraction(BR_SIDE_W,width,BR_REF_W):width;
    br_keys.h=height;
    br_keys.x=br_keys.state.sidebar?0:(width-br_keys.w)/2;
    br_keys.y=(height-br_keys.h)/2;
    br_keys.state.w=br_keys.w; br_keys.state.h=br_keys.h;
    if (!available || !br_input_active(now)) {
        br_keys.state.open=br_keys.ready=br_keys.touching=false;
        memset(br_keys.releasing,0,sizeof br_keys.releasing);
        memset(br_keys.held,0,sizeof br_keys.held);
    }
    br_keys.heartbeat=available ? now : 0;
    BrMenu state=br_keys.state;
    // Switch 2 keeps presenting the game under the overlay. Only the
    // blocking Switch 1 menu pauses measurement. Sleep gaps are excluded
    // by the frame sampler on both runtimes.
    __atomic_store_n(&br_keys.lock,0,__ATOMIC_RELEASE);
    return state;
}

// Only used when the driver cannot create a scalable texture view.
static void br_touch_extent(int width,int height) {
    if (__atomic_exchange_n(&br_keys.lock,1,__ATOMIC_ACQUIRE)) return;
    br_keys.w=br_keys.state.w=width; br_keys.h=br_keys.state.h=height;
    br_keys.x=br_keys.state.sidebar?0:(br_keys.view_w-width)/2;
    br_keys.y=(br_keys.view_h-height)/2;
    __atomic_store_n(&br_keys.lock,0,__ATOMIC_RELEASE);
}

// Taps and the D-pad share actions. No driver calls while the input lock is held.
static void br_defaults(BrMenu *m) {
    m->hidden=m->graphics=false;
    m->mode=3; m->corner=m->console=0;
    m->opacity=75; m->sidebar=iz_hud_sidebar;
    m->page=BR_HOME_PAGE; m->cap=0;
    m->row=BR_VISIBILITY;
    br_mode_request(0);
}

static void br_action(BrMenu *m,bool back) {
    if(m->page==BR_PATCH_PAGE) {
        const unsigned pos=m->row-BR_END;
        if(pos<br_patch_visible(m)) iz_ips_request((int)(pos+m->patch_offset));
        else if(pos+1==br_count(m)) br_back(m);
        else {
            unsigned total=(unsigned)iz_ips_count();
            unsigned pages=(total+BR_PATCH_PAGE_SIZE-1)/BR_PATCH_PAGE_SIZE;
            m->patch_offset=(m->patch_offset/BR_PATCH_PAGE_SIZE+(back?pages-1:1))%pages*BR_PATCH_PAGE_SIZE;
            m->row=BR_END;
        }
        return;
    }
    switch (m->row) {
    case BR_VISIBILITY: m->hidden=!m->hidden; break;
    case BR_MODE_ROW: m->mode=(m->mode+(back?2:0))%4+1; break;
    case BR_POSITION: m->corner=(m->corner+(back?3:1))%4; break;
    case BR_OPACITY:
        if (m->can_blend) m->opacity=back?(m->opacity<=25?100:m->opacity-25):(m->opacity>=100?25:m->opacity+25);
        break;
    case BR_CONSOLE:
        if(m->can_mode) {
            m->console=(m->console+(back?2:1))%3;
            br_mode_request(m->console);
        }
        break;
    case BR_MEMORY: m->graphics=!m->graphics; break;
    case BR_LAYOUT: m->sidebar=!m->sidebar; break;
    case BR_MEASURE: m->page=BR_TEST_PAGE; m->row=BR_START_TEST; break;
    case BR_START_TEST: {
        bool start=!br_measure_running();
        br_measure_request(start);
        if (start) m->open=false;
        break;
    }
    case BR_TEST_BACK: br_back(m); break;
    case BR_VIDEO: m->page=BR_GRAPHICS_PAGE; m->row=BR_CAP; break;
    case BR_SETTINGS: m->page=BR_VIEW_PAGE; m->row=BR_MODE_ROW; break;
    case BR_SETTINGS_BACK:
    case BR_RETURN: br_back(m); break;
    case BR_CAP: m->cap=(m->cap+(back?5:1))%6; break;
    case BR_PATCHES:
        if(iz_ips_count()) { m->page=BR_PATCH_PAGE; m->patch_offset=0; m->row=BR_END; }
        else m->open=false;
        break;
    case BR_RESUME: m->open=false; break;
    }
}

static bool br_pad_event(unsigned id,uint64_t keys,uint64_t now) {
    if (id==0x20) id=8;
    else if (id>=8) return false;
    if (__atomic_exchange_n(&br_keys.lock,1,__ATOMIC_ACQUIRE)) return false;
    BrMenu *m=&br_keys.state;
    uint64_t old=br_keys.previous[id], down=keys & ~old;
    br_keys.previous[id]=keys;
    bool consume=false;
    if (br_input_active(now)) {
        const bool pressed=br_keys_combo(iz_hud_keys,keys);
        bool combo=pressed && !br_keys_combo(iz_hud_keys,old);
        if (iz_hud_keys==BR_KEYS_HOLD) {
            if (!pressed) br_keys.held[id]=0;
            else if (combo) br_keys.held[id]=now;
            combo=pressed && br_keys.held[id] && now>=br_keys.held[id] &&
                  now-br_keys.held[id]>=UINT64_C(1000000000);
            if (combo) br_keys.held[id]=0;
            if (pressed) consume=true;
        }
        if (br_keys.releasing[id]) {
            if (!(keys & (br_keys_mask(iz_hud_keys)|BR_A|BR_B|BR_Y|BR_L|BR_R|BR_U|BR_D))) br_keys.releasing[id]=false;
            consume=true;
        } else if (!m->open && combo) {
            br_keys.owner=id;
            m->open=true; m->page=BR_HOME_PAGE; m->row=0;
            br_keys.ready=br_keys.touching=false;
            br_keys.releasing[id]=true;
            consume=true;
        } else if (m->open) {
            consume=true;
            if (id==br_keys.owner) {
                if (combo || ((down & BR_B) && m->page==BR_HOME_PAGE) || (m->row==br_resume() && (down & BR_A))) {
                    m->open=false;
                    br_keys.releasing[id]=true;
                } else if (down & BR_B) br_back(m);
                else if (down & BR_Y) br_defaults(m);
                else if (down & BR_U) m->row=br_first(m)+(m->row-br_first(m)+br_count(m)-1)%br_count(m);
                else if (down & BR_D) m->row=br_first(m)+(m->row-br_first(m)+1)%br_count(m);
                else if ((down & BR_A) || ((down & (BR_L|BR_R)) && m->page!=BR_TEST_PAGE)) {
                    br_action(m,(down & BR_L)!=0);
                    if (!m->open) br_keys.releasing[id]=true;
                }
            }
        }
    }
    __atomic_store_n(&br_keys.lock,0,__ATOMIC_RELEASE);
    return consume;
}

// Only the five standard 40-byte Npad records have this layout. A batch
// is newest first. Process the edge once, then mask that batch together.
static void br_poll_touch(uint64_t now);
static void br_pad_samples(void *states,int count,const uint32_t *id) {
    if (!states || !id || count<=0 || count>17) return;
    uint8_t *first=states;
    uint64_t buttons;
    memcpy(&buttons,first+8,sizeof buttons);
    const uint64_t now=armTicksToNs(armGetSystemTick());
    const bool consume=br_pad_event(*id,buttons,now);
    static BrChord chords[9];
    const unsigned port=*id==0x20?8:*id;
    if (br_keys_pair(iz_hud_keys) && port<9 && (*id<8 || *id==0x20) && br_input_active(now))
        br_filter_chord(&chords[port],states,count,now/1000000,consume);
    if (consume) {
        for (int i=0;i<count;++i) memset(first+i*40+8,0,24);
        br_poll_touch(now);
    }
}

typedef void (*BrOnePad)(void *,const uint32_t *);
typedef int (*BrManyPads)(void *,int,const uint32_t *);
static BrOnePad br_one[5];
static BrManyPads br_many[5];
#define BR_PAD_READER(N) \
    static void br_one_##N(void *s,const uint32_t *id) { br_one[N](s,id); br_pad_samples(s,1,id); } \
    static int br_many_##N(void *s,int n,const uint32_t *id) { \
        int got=br_many[N](s,n,id); if (got>0 && got<=n) br_pad_samples(s,got,id); return got; }
BR_PAD_READER(0)
BR_PAD_READER(1)
BR_PAD_READER(2)
BR_PAD_READER(3)
BR_PAD_READER(4)
#undef BR_PAD_READER

// Capacitive input is optional. Only consume touches when the game reads
// standard touch states and a visible menu owns the controller.
static int br_hit(const BrMenu *m,int x,int y) {
    if (x<0 || y<0 || x>=m->w || y>=m->h) return -1;
    const int base=m->sidebar?BR_SIDE_W:1280;
    x=x*base/m->w;
    y=y*BR_REF_H/m->h;
    const int left=bv_left(m->sidebar);
    if (x<left || x>=left+bv_span(m->sidebar) || y<BR_ROW_Y) return -1;
    if (y>=BR_KEYS_Y) {
        const int col=bv_key_hit(m->sidebar,x,y);
        return col==0?BR_SELECT:col==1?BR_BACK:col==2?BR_DEFAULTS:-1;
    }
    int row=(y-BR_ROW_Y)/BR_STEP;
    return row<(int)br_count(m) && (y-BR_ROW_Y)%BR_STEP<BR_ROW_H?row+(int)br_first(m):-1;
}

static void br_touch_samples(void *dst,int count,int cap) {
    if (!dst || count<1 || count>17 || cap<1 || cap>16) return;
    if (__atomic_exchange_n(&br_keys.lock,1,__ATOMIC_ACQUIRE)) return;
    BrMenu *m=&br_keys.state;
    unsigned fingers=0,tx=0,ty=0;
    uint8_t *raw=dst;
    memcpy(&fingers,raw+8,4);
    if (m->open && br_input_active(armTicksToNs(armGetSystemTick()))) {
        if (fingers==1) {
            memcpy(&tx,raw+32,4); memcpy(&ty,raw+36,4);
            if (tx>=1280 || ty>=720) br_keys.cancelled=true;
            else if (br_keys.ready) {
                int row=br_hit(m,(int)tx*br_keys.view_w/1280-br_keys.x,(int)ty*br_keys.view_h/720-br_keys.y);
                if (!br_keys.touching) {
                    br_keys.touching=true; br_keys.touch_row=row;
                    br_keys.touch_x=(int)tx; br_keys.touch_y=(int)ty;
                }
                int dx=(int)tx-br_keys.touch_x,dy=(int)ty-br_keys.touch_y;
                if (row!=br_keys.touch_row || dx*dx+dy*dy>24*24) br_keys.cancelled=true;
            }
        } else if (!fingers) {
            if (br_keys.touching && !br_keys.cancelled && br_keys.touch_row>=0) {
                if (br_keys.touch_row==BR_DEFAULTS) br_defaults(m);
                else if (br_keys.touch_row==BR_BACK) br_back(m);
                else {
                    if (br_keys.touch_row!=BR_SELECT) m->row=(unsigned)br_keys.touch_row;
                    br_action(m,false);
                }
            }
            br_keys.ready=true; br_keys.touching=br_keys.cancelled=false;
        } else br_keys.cancelled=true;
        for (int i=0;i<count;i++) memset(raw+i*(16+40*cap)+8,0,4);
    }
    __atomic_store_n(&br_keys.lock,0,__ATOMIC_RELEASE);
}

typedef void (*BrTouch)(void *);
typedef int (*BrTouches)(void *,int);
static BrTouch br_touch_one[17];

// Some games never request touch data. Poll only while a controller has
// opened a menu and the game is not supplying fresh samples itself.
static uint64_t br_last_touch,br_last_poll;
static unsigned br_poll_lock,br_touch_seen,br_touch_initialized;
static void (*br_touch_init_real)(void);
static void br_touch_init(void) {
    br_touch_init_real();
    __atomic_store_n(&br_touch_initialized,1,__ATOMIC_RELEASE);
}
static void br_game_touch(void *dst,int count,int cap) {
    if (!dst || count<1 || count>17) return;
    __atomic_store_n(&br_last_touch,armTicksToNs(armGetSystemTick()),__ATOMIC_RELEASE);
    br_touch_samples(dst,count,cap);
}
static void br_poll_touch(uint64_t now) {
    if (__atomic_exchange_n(&br_poll_lock,1,__ATOMIC_ACQUIRE)) return;
    const uint64_t last=__atomic_load_n(&br_last_touch,__ATOMIC_ACQUIRE);
    if ((last && now-last<150000000) || (br_last_poll && now-br_last_poll<8000000)) goto done;
    if (__atomic_exchange_n(&br_keys.lock,1,__ATOMIC_ACQUIRE)) goto done;
    bool open=br_keys.state.open && br_input_active(now);
    __atomic_store_n(&br_keys.lock,0,__ATOMIC_RELEASE);
    if (!open) goto done;
    br_last_poll=now;
    static BrTouch query;
    static bool resolved;
    if (!resolved) {
        resolved=true;
        query=nx2_symbol("_ZN2nn3hid19GetTouchScreenStateILm16EEEvPNS0_16TouchScreenStateIXT_EEE");
        if (query && !last && !__atomic_load_n(&br_touch_initialized,__ATOMIC_ACQUIRE)) {
            void (*init)(void)=nx2_symbol("_ZN2nn3hid21InitializeTouchScreenEv");
            if (init) {
                init();
                __atomic_store_n(&br_touch_initialized,1,__ATOMIC_RELEASE);
            } else query=NULL;
        }
        nx2_log("[overlay] Touch polling: %s.\n",query?"SDK":"not available");
    }
    if (query) {
        _Alignas(16) uint32_t sample[(16+40*16)/4]={0};
        query(sample);
        if (sample[2] && !br_touch_seen) {
            br_touch_seen=1;
            nx2_log("[overlay] First touch sample received.\n");
        }
        br_touch_samples(sample,1,16);
    }
done:
    __atomic_store_n(&br_poll_lock,0,__ATOMIC_RELEASE);
}
static BrTouches br_touch_many[17];
#define BR_TOUCH(n) \
    static void br_touch_##n(void *s) {br_touch_one[n](s);br_game_touch(s,1,n);} \
    static int br_touches_##n(void *s,int k) {int got=br_touch_many[n](s,k);if(got<=k)br_game_touch(s,got,n);return got;}
BR_TOUCH(1) BR_TOUCH(2) BR_TOUCH(4) BR_TOUCH(8) BR_TOUCH(10) BR_TOUCH(16)
#undef BR_TOUCH
static void *br_touch_controller(const char *name,bool many) {
    const char *p=name+(many?35:34);
    unsigned n=0;
    while (*p>='0' && *p<='9' && n<17) n=n*10+(*p++-'0');
    if (*p!='E' || !strstr(p,"TouchScreenState")) return NULL;
    void *fn=nx2_symbol(name);
    if (!fn) return NULL;
    switch(n) {
#define BR_BIND(k) case k: if (many) {br_touch_many[k]=fn;return br_touches_##k;} br_touch_one[k]=fn;return br_touch_##k;
    BR_BIND(1) BR_BIND(2) BR_BIND(4) BR_BIND(8) BR_BIND(10) BR_BIND(16)
#undef BR_BIND
    default: return NULL;
    }
}

void *br_hud_controller(const char *name) {
    if (!iz_game_hud_mode || (!iz_hud_menu && !iz_hud_dynamic)) return NULL;
    if (!strcmp(name,"_ZN2nn2oe16GetOperationModeEv")) {
        br_real_operation=nx2_symbol(name);
        return br_real_operation?(void *)br_operation:NULL;
    }
    if (!iz_hud_menu) return NULL;
    if (!strcmp(name,"_ZN2nn2oe18GetPerformanceModeEv")) {
        br_real_performance=nx2_symbol(name);
        return br_real_performance?(void *)br_performance:NULL;
    }
    if (!strcmp(name,"_ZN2nn2oe25TryPopNotificationMessageEPj")) {
        br_real_pop=nx2_symbol(name);
        return br_real_pop?(void *)br_pop:NULL;
    }
    if (strncmp(name,"_ZN2nn3hid",10)) return NULL;
    if (!strcmp(name,"_ZN2nn3hid21InitializeTouchScreenEv")) {
        br_touch_init_real=nx2_symbol(name);
        return br_touch_init_real?(void *)br_touch_init:NULL;
    }
    if (!strncmp(name+10,"19GetTouchScreenStateILm",24)) return br_touch_controller(name,false);
    if (!strncmp(name+10,"20GetTouchScreenStatesILm",25)) return br_touch_controller(name,true);
    static const char *const types[]={"16NpadFullKeyState","16NpadJoyDualState","16NpadJoyLeftState",
                                      "17NpadHandheldState","17NpadJoyRightState"};
    static const BrOnePad single[]={br_one_0,br_one_1,br_one_2,br_one_3,br_one_4};
    static const BrManyPads batch[]={br_many_0,br_many_1,br_many_2,br_many_3,br_many_4};
    bool many=!strncmp(name+10,"13GetNpadStatesEPNS0_",21);
    if (!many && strncmp(name+10,"12GetNpadStateEPNS0_",20)) return NULL;
    const char *type=name+(many?31:30);
    for (unsigned i=0;i<5;++i) {
        size_t len=strlen(types[i]);
        if (strncmp(type,types[i],len) || strcmp(type+len,many?"EiRKj":"ERKj")) continue;
        void *fn=nx2_symbol(name);
        if (!fn) return NULL;
        if (many) { br_many[i]=(BrManyPads)fn; return (void *)batch[i]; }
        br_one[i]=(BrOnePad)fn;
        return (void *)single[i];
    }
    return NULL;
}
