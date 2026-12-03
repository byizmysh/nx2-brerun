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
        snprintf(directory, sizeof directory, "%s/%s%s", argv[1], command, mods ? "/modsets.inbox" : "");
        assert(iz_network_acquire());
        const bool opened = mods ? iz_transfer_open_mods(&transfer, directory, "Игра <test> \"quoted\"", htonl(INADDR_LOOPBACK), port, random) :
            iz_transfer_open(&transfer, directory, htonl(INADDR_LOOPBACK), port, 0, random);
        if (!opened) { iz_network_release(); puts("failed"); fflush(stdout); continue; }
        struct sockaddr_in addr; socklen_t length = sizeof addr;
        assert(!getsockname(transfer.listener, (struct sockaddr *)&addr, &length)); port = ntohs(addr.sin_port);
        assert(!pthread_create(&worker, NULL, serve, &transfer)); active = true;
        printf("ready %u %s\n", port, transfer.code); fflush(stdout);
    }
    assert(!active && !ftp_active);
}
