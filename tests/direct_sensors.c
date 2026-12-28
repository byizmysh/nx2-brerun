#include <assert.h>
#include "direct_session_report.h"
typedef unsigned u32;
typedef int s32,PsmChargerType;
enum { PsmChargerType_Unconnected,PsmChargerType_EnoughPower,PsmChargerType_LowPower };
#define R_SUCCEEDED(n) (!(n))
static unsigned polls,clients,fail;
static int psmInitialize(void){++polls;clients+=!fail;return fail;}
typedef struct { unsigned battery_charge_percentage,battery_charging; } PsmBatteryChargeInfoFields;
static unsigned raw,charging=2,level,sample,observed;
int br_measure_sampling(void){return sample;}
void br_measure_charge(uint64_t ms,unsigned value){assert(ms);observed=value;}
static int psmGetBatteryChargeInfoFields(PsmBatteryChargeInfoFields *f){f->battery_charge_percentage=raw;return 0;}
static int psmGetBatteryChargePercentage(u32 *v){*v=level;return 0;}
static int psmGetChargerType(int *v){*v=charging;return 0;}
static void psmExit(void){--clients;}
static int tcInitialize(void){clients+=!fail;return fail;}
static int tcGetSkinTemperatureMilliC(s32 *v){*v=32600;return 0;}
static void tcExit(void){--clients;}
#include "direct_sensors.inc"
int main(void) {
    BrRun r={0};
    br_sensor_poll(&r,0,true);
    assert(!polls && !br_sensor_get());
    r.read_bytes=2<<20;r.read_us=100000;
    br_sensor_poll(&r,2000,false);
    uint64_t s=br_sensor_get();
    assert(polls==1 && !clients && (s&255)==1 && ((s>>8)&255)==34 && (s>>32)==21 && ((s>>16)&3)==2);
    br_sensor_poll(&r,4000,false);
    assert(polls==1 && !(br_sensor_get()>>32));
    fail=1;
    br_sensor_poll(&r,14000,false);
    assert(!clients && polls==2 && !br_sensor_get());
    br_sensor_poll(&r,30000,false);
    assert(!clients && polls==2 && !br_sensor_get());
    fail=0; charging=0; sample=1; level=51;
    for(unsigned i=0;i<=60;++i) {
        raw=51000-10*i;
        br_sensor_poll(&r,40000+i*2000,i==0);
        assert(observed==raw && !clients);
        assert(((br_sensor_get()>>18)&2047)==(i==60?168:0));
    }
    raw=65000; br_sensor_poll(&r,162000,false);
    assert(!observed && !((br_sensor_get()>>18)&2047));
    charging=1; br_sensor_poll(&r,164000,false);
    assert(!observed && !clients);
    BrDrain t={0};
    for (unsigned i=0;i<18;i++) assert(!br_minutes_left(&t,i*10000,80000-i/9*1000,false));
    assert(br_minutes_left(&t,180000,78000,false)==117);
    assert(!br_minutes_left(&t,250000,77000,false));
    assert(!br_minutes_left(&t,251000,79000,false));
    assert(!br_minutes_left(&t,252000,0,false));
}
