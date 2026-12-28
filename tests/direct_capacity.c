#include <string.h>
#include <assert.h>
#include "game_account.h"
typedef uint32_t u32;
typedef int64_t s64;
static bool mounted;
static bool iz_has_sd_cache_storage(void) { return mounted; }
IzDirectCapacity iz_direct_capacity;
#include "direct_capacity.inc"
int main(void) {
    unsigned char raw[0x4008] = {1,0,0,0,0,0x40};
    NupPackage base = {.meta_size = sizeof raw};
    const NupPackage *layers[] = {&base};
    unsigned char alice[16] = {1}, bob[16] = {2};
    s64 data, journal;
    assert(!iz_sd_size_binding("_ZN2nn2fs15GetSaveDataSizeEPlS1_RKNS_7account3UidE"));
    assert(!iz_sd_size_binding("_ZN2nn2fs21GetDeviceSaveDataSizeEPlS1_"));
    assert(br_device_extend(1,1) && br_device_size(&data,&journal));
    mounted = true;
    assert(iz_sd_size_binding("_ZN2nn2fs15GetSaveDataSizeEPlS1_RKNS_7account3UidE") == iz_sd_size);
    assert(!iz_sd_size(&data, &journal, bob) && data > 0 && journal > 0);
    raw[8 + 0x3082] = 4;
    raw[8 + 0x308a] = 1;
    raw[8 + 0x3092] = 9;
    raw[8 + 0x309a] = 3;
    extern bool read_fact(void *, uint64_t, void *, size_t);
    Nup nup = {.source = {.user = raw, .read = read_fact, .size = sizeof raw}};
    uint32_t languages=0;
    raw[8+0x302c]=0xfd;
    raw[8+0x302d]=0x13;
    iz_direct_capacity = iz_nup_control(&nup, layers, 1, &languages);
    assert(languages==0x13fd);
    assert(!iz_nup_control(&nup,layers,0,&languages).data && !languages);
    assert(iz_sd_size_binding("_ZN2nn2fs20ExtendDeviceSaveDataEll")==br_device_extend);
    assert(iz_sd_size_binding("_ZN2nn2fs21GetDeviceSaveDataSizeEPlS1_")==br_device_size);
    assert(!br_device_size(&data,&journal) && data==9*65536 && journal==3*65536);
    assert(br_device_size(NULL,NULL) && !br_device_size(&data,NULL) && data==9*65536);
    assert(!br_device_extend(16*65536,1));
    assert(br_device_extend(-1,1) && br_device_extend(INT64_MAX,0));
    assert(!iz_sd_size(&data,&journal,bob) && data == 262144 && journal == 65536);
    assert(!iz_sd_extend(alice, 524288, 1024));
    assert(!iz_sd_size(&data,&journal,alice) && data == 524288 && journal == 65536);
    assert(!iz_sd_size(&data,&journal,bob) && data == 262144);
    assert(!br_device_size(&data,&journal) && data==16*65536 && journal==3*65536);
    assert(br_device_extend(1,INT64_MAX));
    assert(!br_device_size(NULL,&journal) && journal==3*65536);
    assert(!br_device_sizes(raw,15).data);
    raw[8 + 0x309f] = 255;
    assert(!iz_nup_capacity(&nup,layers,1).device.data);
    assert(iz_nup_capacity(&nup,layers,1).data==262144);
    raw[8 + 0x309f] = 0;
    assert(iz_sd_extend(alice, -1, 0) && iz_sd_extend(alice, INT64_MAX, 1));
    raw[8 + 0x3087] = 255;
    assert(!iz_nup_capacity(&nup, layers, 1).data);
    assert(iz_nup_capacity(&nup,layers,1).device.data==9*65536);
    base.meta_size--;
    languages=UINT32_MAX;
    assert(!iz_nup_control(&nup, layers, 1, &languages).journal && !languages);
}
bool read_fact(void *data, uint64_t pos, void *dest, size_t length) {
    assert(pos + length <= 0x4008);
    memcpy(dest, (unsigned char *)data + pos, length);
    return true;
}
