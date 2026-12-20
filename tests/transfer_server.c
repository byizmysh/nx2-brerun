// Drive the actual HTTP receiver through repeatable starts and stops in one process.
#include "transfer.h"
#include "mod_ftp.h"
#include <arpa/inet.h>
#include <assert.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef IZ_TEST_AUTO_MODS
#include "layered/modimport.h"
static char mod_data[512];
static bool stop_install(void *context) { return atomic_load(&((IzTransfer *)context)->stop); }
static void install_progress(void *context, const char *path) {
    (void)context; (void)path;
    if (getenv("BRERUN_SLOW_INSTALL")) usleep(100000);
}
static bool install_mod(void *context, const char *archive, char *message, size_t room) {
    return iz_modarchive_auto(mod_data,archive,UINT64_C(0x0100000000010000),true,stop_install,install_progress,context,message,room) >= 0;
}
#endif
static void *serve(void *p) { iz_transfer_run(p); return NULL; }
static void *serve_ftp(void *p) { iz_mod_ftp_run(p); return NULL; }
int main(int argc, char **argv) {
    assert(argc == 2);
    IzTransfer transfer = {0}; pthread_t worker; bool active = false;
    char command[32], directory[512]; uint64_t random; unsigned port = 0;
    pthread_t ftp_worker; bool ftp_active = false;
    char ftp_data[512], atmosphere[512];
    snprintf(ftp_data, sizeof ftp_data, "%s/ftp", argv[1]);
    snprintf(atmosphere, sizeof atmosphere, "%s/atmosphere/romfs", argv[1]);
    while (scanf("%31s %" SCNu64, command, &random) == 2) {
        if (!strcmp(command, "ftp")) {
            assert(!ftp_active && random > 0 && random <= 65535 && iz_network_acquire());
            assert(iz_mod_ftp_open(ftp_data, atmosphere, htonl(INADDR_LOOPBACK), (uint16_t)random));
            assert(!pthread_create(&ftp_worker, NULL, serve_ftp, NULL)); ftp_active = true;
            puts("ftp ready"); fflush(stdout); continue;
        }
        if (!strcmp(command, "stopftp")) {
            assert(ftp_active); iz_mod_ftp_stop_request();
            assert(!pthread_join(ftp_worker, NULL)); iz_network_release(); ftp_active = false;
            puts("ftp stopped"); fflush(stdout); continue;
        }
        if (!strcmp(command, "progress")) {
            assert(active); printf("progress %" PRIu64 "\n", atomic_load(&transfer.received));
            fflush(stdout); continue;
        }
        if (!strcmp(command, "totals")) {
            assert(active);
            const IzTransferTotals totals = iz_transfer_totals(&transfer);
            printf("%u %" PRIu64 "\n", totals.files, totals.bytes); fflush(stdout); continue;
        }
        if (!strcmp(command, "queue")) {
            IzTransferQueue queue; unsigned revision;
            assert(active);
            bool snapshot = false;
            for (unsigned attempt = 0; attempt < 100 && !snapshot; ++attempt) {
                snapshot = iz_transfer_queue(&transfer, &queue, &revision);
                if (!snapshot) usleep(1000);
            }
            assert(snapshot);
            printf("{\"revision\":%u,\"speed\":%" PRIu64 ",\"eta\":%" PRIu64 ",\"items\":[", revision,
                atomic_load(&transfer.bytes_per_second), atomic_load(&transfer.seconds_left));
            for (unsigned i = 0; i < queue.count; ++i)
                printf("%s{\"name\":\"%s\",\"size\":%" PRIu64 ",\"state\":%d}", i ? "," : "",
                    queue.items[i].name, queue.items[i].size, queue.items[i].state);
            puts("]}"); fflush(stdout); continue;
        }
        if (!strcmp(command, "cancel")) {
            iz_transfer_request(&transfer, atomic_load(&transfer.job), IZ_TRANSFER_CANCEL);
            puts("cancel requested"); fflush(stdout); continue;
        }
        if (active) {
            atomic_store(&transfer.stop, true); assert(!pthread_join(worker, NULL));
            iz_transfer_close(&transfer); iz_network_release(); active = false;
        }
        if (!strcmp(command, "quit")) {
            if (ftp_active) {
                iz_mod_ftp_stop_request(); assert(!pthread_join(ftp_worker, NULL));
                iz_network_release(); ftp_active = false;
            }
            break;
        }
        bool mods = strcmp(command, "rom") != 0;
        snprintf(directory, sizeof directory, "%s/%s%s", argv[1], command, mods ? "/downloads" : "");
        assert(iz_network_acquire());
        const bool opened = mods ? iz_transfer_open_mods(&transfer, directory, "Game Ω <test> \"quoted\"", htonl(INADDR_LOOPBACK), port, random) :
            iz_transfer_open(&transfer, directory, htonl(INADDR_LOOPBACK), port, 0, random);
        if (!opened) { iz_network_release(); puts("failed"); fflush(stdout); continue; }
#ifdef IZ_TEST_AUTO_MODS
        if (mods) {
            snprintf(mod_data,sizeof mod_data,"%s/%s",argv[1],command);
            transfer.install_mod = install_mod;
            transfer.install_context = &transfer;
        }
#endif
        struct sockaddr_in addr; socklen_t length = sizeof addr;
        assert(!getsockname(transfer.listener, (struct sockaddr *)&addr, &length)); port = ntohs(addr.sin_port);
        assert(!pthread_create(&worker, NULL, serve, &transfer)); active = true;
        printf("ready %u %s\n", port, transfer.code); fflush(stdout);
    }
    assert(!active && !ftp_active);
}
