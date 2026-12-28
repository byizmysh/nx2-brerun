// Compare startup profiles against the physical display and a read-only PSM double.
#include <assert.h>
#include <stdio.h>
#include "direct_performance.h"

typedef int Result;
typedef enum { PsmChargerType_Unconnected, PsmChargerType_EnoughPower,
               PsmChargerType_LowPower, PsmChargerType_NotSupported } PsmChargerType;
static PsmChargerType charger;
static int init_rc,query_rc;
static unsigned init_count,query_count,exits;
static Result psmInitialize(void) { ++init_count; return init_rc; }
static Result psmGetChargerType(PsmChargerType *out) {
    ++query_count;
    *out=charger;
    return query_rc;
}
static void psmExit(void) { ++exits; }
#define __SWITCH2__ 1
#define R_SUCCEEDED(rc) ((rc)==0)
#include "direct_power.h"

static BrPerformance br_power_launch(BrPerformance p,bool classic,unsigned display) {
    BrPowerState state;
    return br_power_begin(&state,p,classic,display);
}
static void test_dynamic(bool classic) {
    BrPerformance saved={.value={[BR_PROFILE]=BR_CUSTOM,[BR_PORTABLE_CAP]=1,[BR_TV_CAP]=3,
        [BR_CHARGE_CAP]=2,[BR_CHARGE_RENDER]=6,[BR_TV_PRESET]=3}};
    BrPowerState state;
    BrRun r={.classic=classic,.serial=1,.host=17};
    charger=PsmChargerType_Unconnected;
    BrPerformance initial=br_power_begin(&state,saved,classic,1);
    assert(br_power_cap(&state)==30);
    charger=PsmChargerType_EnoughPower;
    assert(!br_power_update(&state,1,0));
    charger=PsmChargerType_Unconnected;
    assert(!br_power_update(&state,1,2000));
    charger=PsmChargerType_LowPower;
    assert(!br_power_update(&state,1,4000));
    assert(!br_power_update(&state,1,5999) && br_power_cap(&state)==30);
    assert(br_power_update(&state,1,6000) && br_power_cap(&state)==40);
    br_power_report(&state,&r);
    assert(r.requested==40 && r.render==(classic?900:0) && r.display==1);
    assert(r.power==(BR_RUN_CHARGING|(classic?BR_RUN_RESTART:0)));
    unsigned queries=query_count;
    assert(!br_power_update(&state,2,8000));
    assert(!br_power_update(&state,2,20000)); // resume
    assert(br_power_update(&state,2,22000) && br_power_cap(&state)==60);
    assert(query_count==queries);
    br_power_report(&state,&r);
    assert(r.requested==60 && r.display==2 && r.power==BR_RUN_RESTART);
    assert(br_advice(&r,17,saved,true)==BR_ADVICE_RESTART);
    assert(!br_power_update(&state,0,24000) && br_power_cap(&state)==60);
    query_rc=1;
    assert(!br_power_update(&state,1,26000));
    assert(br_power_update(&state,1,28000) && br_power_cap(&state)==30);
    br_power_report(&state,&r);
    assert(r.requested==30 && !r.power && !r.render && r.display==1);
    assert(!br_performance_changed(state.launch,initial));
    query_rc=0;
    saved.value[BR_PORTABLE_CAP]=0;
    br_power_begin(&state,saved,classic,1);
    assert(br_power_cap(&state)==40);
    charger=PsmChargerType_Unconnected;
    assert(!br_power_update(&state,1,30000));
    assert(br_power_update(&state,1,32000) && !br_power_cap(&state));
    br_power_report(&state,&r);
    assert(!r.requested && r.power==(classic?BR_RUN_RESTART:0));
}
int main(void) {
    BrPerformance p;
    assert(br_decode_performance("0000000000031323",&p) && br_tuning_digits(p)==16);
    charger=PsmChargerType_EnoughPower;
    assert(!br_performance_changed(br_power_launch(p,true,1),br_launch_profile(p,true,1)));
    assert(!br_decode_performance("00000000000313234",&p));
    assert(!br_decode_performance("000000000003132350",&p));
    assert(!br_decode_performance("00000000000313234:",&p));
    assert(br_decode_performance("000000000003132326",&p) && br_tuning_digits(p)==18);
    assert(br_tuning_row(br_tuning_rows(true)-1,true)==BR_CHARGE_RENDER);
    assert(br_tuning_row(br_tuning_rows(false)-1,false)==BR_CHARGE_CAP);
    p.value[BR_POWER]=p.value[BR_BOOST]=1;
    p.value[BR_FORCE_FPS]=3;
    for (unsigned i=0;i<4;++i) {
        p.value[BR_PROFILE]=i;
        for (unsigned display=0;display<=3;++display) {
            if (i==BR_CUSTOM && display==1) continue;
            assert(!br_performance_changed(br_power_launch(p,true,display),br_launch_profile(p,true,display)));
        }
    }
    assert(!init_count && !query_count && !exits);
    BrPerformance original=p;
    BrPerformance normal=br_launch_profile(p,true,1);
    init_rc=1;
    assert(!br_performance_changed(br_power_launch(p,true,1),normal));
    assert(init_count==1 && !query_count && !exits);
    init_rc=0; query_rc=1;
    assert(!br_performance_changed(br_power_launch(p,true,1),normal));
    query_rc=0;
    charger=PsmChargerType_Unconnected;
    assert(!br_performance_changed(br_power_launch(p,true,1),normal));
    charger=PsmChargerType_NotSupported;
    assert(!br_performance_changed(br_power_launch(p,true,1),normal));
    charger=PsmChargerType_LowPower;
    BrPerformance active=br_power_launch(p,true,1);
    assert(active.value[BR_RENDER]==5 && active.value[BR_PACING]==2);
    assert(!active.value[BR_POWER] && !active.value[BR_BOOST] && !active.value[BR_FORCE_FPS]);
    assert(br_display_fps(active,0)==40 && br_display_fps(active,1)==60);
    assert(!br_performance_changed(p,original));
    BrRun last={.serial=2,.host=55,.classic=1,.display=1};
    br_run_request(&last,active);
    assert(last.requested==40 && last.render==900);
    assert(br_advice(&last,55,p,true)==BR_ADVICE_LOW);
    p.value[BR_CHARGE_CAP]=3;
    assert(br_advice(&last,55,p,true)==BR_ADVICE_PROFILE);
    charger=PsmChargerType_EnoughPower;
    BrPerformance native=br_launch_effective(br_power_launch(p,false,1),false);
    assert(!native.value[BR_RENDER] && !native.value[BR_BOOST] && br_display_fps(native,0)==60);
    p.value[BR_CHARGE_CAP]=0;
    unsigned before=init_count;
    assert(!br_performance_changed(br_power_launch(p,false,1),br_launch_profile(p,false,1)));
    assert(init_count==before);
    for (unsigned i=1;i<10;++i) {
        p.value[BR_CHARGE_RENDER]=i;
        active=br_power_launch(p,true,1);
        assert(active.value[BR_RENDER]==i-1 && br_display_fps(active,0)==30);
    }
    p.value[BR_CHARGE_RENDER]=0;
    p.value[BR_CHARGE_CAP]=4;
    p.value[BR_PORTABLE_PRESET]=3;
    active=br_launch_effective(br_power_launch(p,true,1),true);
    assert(active.value[BR_RENDER]==4 && br_display_fps(active,0)==120);
    test_dynamic(false);
    test_dynamic(true);
    puts("PASS both Direct power policies, cable bounce, suspend, fallback and deferred resolution");
    assert(init_count==exits+1 && exits==query_count);
    puts("PASS launch charger detection, dock priority, PSM failures, display caps, parked controls and report matching");
}
