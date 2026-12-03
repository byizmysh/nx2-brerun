#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <switch/sf/cmif.h>
#include "preselected.h"

#define APP_PROXY 13u
#define APP_FUNCTIONS 28u

static _Alignas(16) uint8_t message[0x100];
static const uint64_t selected[2] = {UINT64_C(0xb887766554433221), UINT64_C(0x887766554433211e)};

/* Build a domain response with the layout used by libounce. */
static void kernel_reply(Result result, u32 object) {
    memset(message, 0, sizeof message);
    HipcHeader *hipc = (HipcHeader *)message;
    hipc->num_data_words = (sizeof(CmifDomainOutHeader) + sizeof(CmifOutHeader) + 16 + (object ? sizeof(u32) : 0)) / 4;
    CmifDomainOutHeader *domain = (CmifDomainOutHeader *)(message + 16);
    domain->num_out_objects = !!object;
    CmifOutHeader *cmif = (CmifOutHeader *)(domain + 1);
    cmif->magic = CMIF_OUT_HEADER_MAGIC;
    cmif->result = result;
    if (object) *(u32 *)(cmif + 1) = object;
}

static void bind_functions(void) {
    memset(message, 0, sizeof message);
    cmifMakeRequest(message, (CmifRequestFormat){.object_id = APP_PROXY, .request_id = 20});
    int inflight;
    assert(!nx2_preselected_before(message, APP_PROXY, &inflight));
    assert(inflight == NX2_PRESEL_INFLIGHT_GET_APP_FUNCS);
    kernel_reply(0, APP_FUNCTIONS);
    assert(!nx2_preselected_after(message, inflight));
    assert(nx2_preselected_app_funcs() == APP_FUNCTIONS);
}

static u32 pop_user(u32 function, u32 kind, Result result, u32 object) {
    memset(message, 0, sizeof message);
    CmifRequest request = cmifMakeRequest(message, (CmifRequestFormat){.object_id = function, .request_id = 1,
        .context = 1, .data_size = sizeof kind});
    memcpy(request.data, &kind, sizeof kind);
    int inflight;
    assert(!nx2_preselected_before(message, APP_PROXY, &inflight));
    kernel_reply(result, object);
    uint8_t original[sizeof message];
    memcpy(original, message, sizeof original);
    const u32 fallback = nx2_preselected_after(message, inflight);
    if (!fallback) assert(!memcmp(original, message, sizeof message));
    CmifResponse parsed;
    assert(cmifParseResponse(&parsed, message, true, 0) == (fallback ? 0u : result));
    if (fallback || !result) assert(cmifResponseGetObject(&parsed) == (fallback ? fallback : object));
    return fallback;
}

static u32 open_storage(u32 id) {
    memset(message, 0, sizeof message);
    cmifMakeRequest(message, (CmifRequestFormat){.object_id = id, .request_id = 0});
    int inflight;
    assert(nx2_preselected_before(message, APP_PROXY, &inflight));
    CmifResponse parsed;
    assert(!cmifParseResponse(&parsed, message, true, 0));
    return cmifResponseGetObject(&parsed);
}

static Result read_storage(u32 id, int64_t offset, void *out, size_t bytes, bool pointer) {
    memset(message, 0, sizeof message);
    CmifRequest request = cmifMakeRequest(message, (CmifRequestFormat){.object_id = id, .request_id = 11,
        .data_size = sizeof offset, .num_out_auto_buffers = 1, .server_pointer_size = pointer ? 0x100 : 0});
    memcpy(request.data, &offset, sizeof offset);
    cmifRequestOutAutoBuffer(&request, out, bytes, HipcBufferMode_Normal);
    int inflight;
    assert(nx2_preselected_before(message, APP_PROXY, &inflight));
    CmifResponse parsed;
    return cmifParseResponse(&parsed, message, true, 0);
}

static void close_storage(u32 id) {
    memset(message, 0, sizeof message);
    cmifMakeCloseRequest(message, id);
    int inflight;
    assert(nx2_preselected_before(message, APP_PROXY, &inflight));
    CmifResponse parsed;
    assert(!cmifParseResponse(&parsed, message, true, 0));
}

int main(void) {
    nx2_preselected_reset(1);
    bind_functions();
    assert(!pop_user(APP_FUNCTIONS, 2, NX2_PRESEL_RESULT_UNAVAIL, 0));

    nx2_preselected_set(selected[0], selected[1]);
    assert(!pop_user(APP_FUNCTIONS, 2, 0, 0x33));
    assert(!pop_user(APP_FUNCTIONS, 0, NX2_PRESEL_RESULT_UNAVAIL, 0));
    assert(!pop_user(APP_FUNCTIONS + 1, 2, NX2_PRESEL_RESULT_UNAVAIL, 0));
    assert(!pop_user(APP_FUNCTIONS, 2, 0x60a, 0));
    for (unsigned repeat = 0; repeat != 24; ++repeat) {
        u32 storage = pop_user(APP_FUNCTIONS, 2, NX2_PRESEL_RESULT_UNAVAIL, 0);
        assert(storage);
        u32 accessor = open_storage(storage);
        assert(accessor);
        memset(message, 0, sizeof message);
        cmifMakeRequest(message, (CmifRequestFormat){.object_id = accessor, .request_id = 0});
        int inflight;
        assert(nx2_preselected_before(message, APP_PROXY, &inflight));
        CmifResponse parsed;
        assert(!cmifParseResponse(&parsed, message, true, sizeof(u64)));
        assert(*(u64 *)parsed.data == NX2_PRESEL_SIZE);
        for (unsigned pointer = 0; pointer < 2; ++pointer) {
            uint8_t bytes[NX2_PRESEL_SIZE + 1];
            memset(bytes, 0xcc, sizeof bytes);
            assert(!read_storage(accessor, 0, bytes, NX2_PRESEL_SIZE, pointer));
            uint32_t magic;
            memcpy(&magic, bytes, sizeof magic);
            assert(magic == NX2_PRESEL_MAGIC && bytes[4] == 1);
            assert(!memcmp(bytes + 8, selected, sizeof selected));
            assert(bytes[NX2_PRESEL_SIZE] == 0xcc);
            assert(!read_storage(accessor, 8, bytes, sizeof selected, pointer));
            assert(!memcmp(bytes, selected, sizeof selected));
            assert(read_storage(accessor, -1, bytes, sizeof selected, pointer) == NX2_PRESEL_RESULT_OOB);
            assert(read_storage(accessor, NX2_PRESEL_SIZE, bytes, 1, pointer) == NX2_PRESEL_RESULT_OOB);
        }
        close_storage(accessor);
        close_storage(storage);
    }
    u32 busy[8];
    for (unsigned i = 0; i < 8; ++i) assert((busy[i] = pop_user(APP_FUNCTIONS, 2, NX2_PRESEL_RESULT_UNAVAIL, 0)) != 0);
    assert(!pop_user(APP_FUNCTIONS, 2, NX2_PRESEL_RESULT_UNAVAIL, 0));
    for (unsigned i = 0; i < 8; ++i) close_storage(busy[i]);
    nx2_preselected_reset(1);
    bind_functions();
    assert(!pop_user(APP_FUNCTIONS, 2, NX2_PRESEL_RESULT_UNAVAIL, 0));
    puts("Passed native libounce CMIF request and response layout, both buffer forms, and profile fallback limits");
}
