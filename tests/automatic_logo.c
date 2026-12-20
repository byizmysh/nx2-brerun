// Device-independent calls made by the real donor preview. Each entry stands
// for metadata returned by HOME. No actual title files or saves are used.
enum { MODE_AUTO=0, IZ_DONOR_MEMORY_FITS=2, NsApplicationControlSource_CacheOnly=0 };
static const u64 guest_id=UINT64_C(0x0400000000005000);
static const u64 choice=UINT64_C(0x0400000000006000);
static const u64 alternative=UINT64_C(0x0400000000007000);
static const u64 edition_home=UINT64_C(0x0100000000008000);
static const u64 edition_program=UINT64_C(0x0400000000008000);
static u64 lfs_ids[512], ticks, need_save=100, need_journal=20;
static int lfs_n,cache_reads,resource_checks;
static int current_logo,alt_logo,alt_fit;
static bool try_logo,unavailable,missing_services,cache_error,bad_save,short_save,slow,bad_family,changed;
static struct {NacpStruct nacp;} cached,*ctl=&cached;
static inline int control_of(u64 id,int source) {
    assert(source==NsApplicationControlSource_CacheOnly && id!=choice && id!=guest_id);
    cache_reads++;
    if (slow) ticks+=UINT64_C(1000000000);
    ctl->nacp.logo_handling=alt_logo==BR_LOGO_AUTO ? 0 : alt_logo==BR_LOGO_MANUAL ? 1 : 7;
    return !cache_error;
}
static inline u64 armGetSystemTick(void) {return ticks;}
static inline u64 armTicksToNs(u64 t) {return t;}
static inline int allowed(u64 id,int prefer) {
    assert(prefer && id!=choice && id!=guest_id);
    return !bad_family;
}
static inline int save_sizes(u64 id,u64 *size,u64 *journal) {
    assert(id!=choice);
    *size=short_save ? need_save-1:need_save;
    *journal=need_journal;
    return !bad_save;
}
