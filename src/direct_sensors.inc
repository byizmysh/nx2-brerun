// SPDX-License-Identifier: GPL-2.0-only
// Publish a fixed-size sample to both renderers. No IPC on game threads.
static unsigned br_sensor_request;
static uint64_t br_sensor_value;
extern int br_measure_sampling(void);
extern void br_measure_charge(uint64_t,unsigned);

typedef struct { uint64_t start,last; unsigned initial,previous; bool precise; } BrDrain;
// Estimated time is meaningful only after a sustained, uninterrupted
// discharge. Do not extrapolate a raw 30 s sample to a session lifetime.
static unsigned br_minutes_left(BrDrain *t,uint64_t ms,unsigned level,bool raw) {
    if (!level || level>100000) { *t=(BrDrain){0}; return 0; }
    if (!t->initial || raw!=t->precise || level>t->previous || ms<=t->last ||
        ms-t->last>25000 || ms-t->start>1200000) {
        *t=(BrDrain){ms,ms,level,level,raw};
        return 0;
    }
    t->last=ms; t->previous=level;
    uint64_t span=ms-t->start;
    unsigned drop=t->initial-level;
    if (span<120000 || drop<(raw?500u:2000u) || drop*36000ull>span*1000) return 0;
    uint64_t minutes=(level*span/drop+30000)/60000;
    return minutes<=1440?(unsigned)minutes:0;
}

uint64_t br_sensor_get(void) {
    __atomic_store_n(&br_sensor_request,1,__ATOMIC_RELAXED);
    return __atomic_load_n(&br_sensor_value,__ATOMIC_ACQUIRE);
}

static void br_sensor_poll(const BrRun *r,uint64_t ms,bool reset) {
    static uint64_t due,old_bytes,old_us;
    static unsigned power;
    static BrDrain trend;
    if (reset) {
        due=power=old_bytes=old_us=0;
        trend=(BrDrain){0};
        __atomic_store_n(&br_sensor_value,0,__ATOMIC_RELEASE);
    }
    const bool sample=br_measure_sampling();
    if (!__atomic_exchange_n(&br_sensor_request,0,__ATOMIC_RELAXED) && !sample) {
        old_bytes=r->read_bytes; old_us=r->read_us;
        return;
    }
    if (sample || !due || ms>=due) {
        unsigned battery=0,cable=0,temp=0,raw=0;
        if (R_SUCCEEDED(psmInitialize())) {
            u32 pct=0;
            PsmChargerType kind;
            if (R_SUCCEEDED(psmGetBatteryChargePercentage(&pct)) && pct<=100) battery=pct+1;
            if (R_SUCCEEDED(psmGetChargerType(&kind))) {
                if (kind==PsmChargerType_EnoughPower || kind==PsmChargerType_LowPower) cable=2;
                else if (kind==PsmChargerType_Unconnected) cable=1;
            }
            if (cable==1 && battery) {
                PsmBatteryChargeInfoFields info={0};
                if (R_SUCCEEDED(psmGetBatteryChargeInfoFields(&info))) {
                    unsigned charge=info.battery_charge_percentage;
                    if (!info.battery_charging && charge>=1000 && charge<=100000 &&
                        charge+6000>=pct*1000 && charge<=pct*1000+6000) raw=charge;
                }
            }
            psmExit();
        }
        if (sample) br_measure_charge(ms,raw);
        if (sample && due && ms<due) temp=(power>>8)&255;
        else if (R_SUCCEEDED(tcInitialize())) {
            s32 skin=0;
            if (R_SUCCEEDED(tcGetSkinTemperatureMilliC(&skin)) && skin>=0 && skin<=100000)
                temp=(unsigned)(skin+500)/1000+1;
            tcExit();
        }
        unsigned level=cable==1 && battery ? (raw?raw:(battery-1)*1000) : 0;
        unsigned minutes=br_minutes_left(&trend,ms,level,raw!=0);
        power=battery|(temp<<8)|(cable<<16)|(minutes<<18);
        if (!due || ms>=due) due=ms+(power?10000:60000);
    }
    unsigned rate=0;
    if (r->read_bytes>old_bytes && r->read_us>old_us) {
        double mbs=(double)(r->read_bytes-old_bytes)*1000000/1048576/(r->read_us-old_us);
        rate=mbs>9999 ? 10000 : (unsigned)(mbs+0.5)+1;
    }
    old_bytes=r->read_bytes; old_us=r->read_us;
    __atomic_store_n(&br_sensor_value,((uint64_t)rate<<32)|power,__ATOMIC_RELEASE);
}
