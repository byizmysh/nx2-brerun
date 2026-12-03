// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "mod_ftp.h"
#include "mod_ftp_vfs.h"
#include "vendor/ftpsrv/ftpsrv.h"
#include <sys/socket.h>
#include <arpa/inet.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>
#ifdef __SWITCH__
#include <switch.h>
static Thread worker;
static bool active, restore_sleep;
#endif
static unsigned network_owners;
static atomic_bool stopping, finished, running, transferring;
static atomic_uint clients;
static _Atomic uint64_t received;
bool iz_network_acquire(void) {
#ifdef __SWITCH__
    if (!network_owners) {
        SocketInitConfig cfg = *socketGetDefaultInitConfig();
        cfg.tcp_rx_buf_size = 256 * 1024;
        cfg.tcp_rx_buf_max_size = 1024 * 1024;
        if (R_FAILED(socketInitialize(&cfg)) && R_FAILED(socketInitializeDefault())) return false;
    }
#endif
    ++network_owners;
    return true;
}
void iz_network_release(void) {
    if (!network_owners || --network_owners) return;
#ifdef __SWITCH__
    socketExit();
#endif
}
bool iz_mod_ftp_open(const char *data, const char *atmosphere, uint32_t ipv4, uint16_t port) {
    if (atomic_load(&running) || !iz_mod_ftp_vfs_open(data, atmosphere)) return false;
    struct FtpSrvConfig cfg = {.anon=true, .no_login=true, .port=port, .bind_ipv4=ipv4, .timeout=120, .max_sessions=4};
    if (ftpsrv_init(&cfg)) { ftpsrv_exit(); return false; }
    atomic_store(&stopping,false); atomic_store(&finished,false); atomic_store(&running,true);
    atomic_store(&transferring,false); atomic_store(&clients,0); atomic_store(&received,0);
    return true;
}
void iz_mod_ftp_run(void *unused) {
    (void)unused;
    while (!atomic_load(&stopping)) {
        if (ftpsrv_loop(100) == FTP_API_LOOP_ERROR_INIT) break;
        struct FtpSrvStats stats; ftpsrv_stats(&stats);
        atomic_store(&clients,stats.clients); atomic_store(&received,stats.received);
        atomic_store(&transferring,stats.transferring);
    }
    ftpsrv_exit();
    atomic_store(&running,false); atomic_store(&finished,true);
}
bool iz_mod_ftp_start(const char *data, const char *atmosphere, char *address, size_t room) {
#ifdef __SWITCH__
    if (active) return false;
    if (!iz_network_acquire()) return false;
    const struct in_addr ip = {.s_addr=(uint32_t)gethostid()};
    char text[INET_ADDRSTRLEN];
    if (!ip.s_addr || ip.s_addr == INADDR_NONE || !inet_ntop(AF_INET,&ip,text,sizeof text) ||
        !iz_mod_ftp_open(data,atmosphere,ip.s_addr,IZ_MOD_FTP_PORT)) { iz_network_release(); return false; }
    Result rc = threadCreate(&worker,iz_mod_ftp_run,NULL,NULL,128*1024,0x2c,-2);
    if (R_SUCCEEDED(rc)) { rc = threadStart(&worker); if (R_FAILED(rc)) threadClose(&worker); }
    if (R_FAILED(rc)) { ftpsrv_exit(); atomic_store(&running,false); atomic_store(&finished,true); iz_network_release(); return false; }
    bool asleep;
    restore_sleep = R_SUCCEEDED(appletIsAutoSleepDisabled(&asleep)) && !asleep && R_SUCCEEDED(appletSetAutoSleepDisabled(true));
    active = true;
    snprintf(address,room,"ftp://%s:%u",text,IZ_MOD_FTP_PORT);
    return true;
#else
    (void)data;(void)atmosphere;(void)address;(void)room;return false;
#endif
}
void iz_mod_ftp_stop_request(void) { atomic_store(&stopping,true); }
IzModFtpStatus iz_mod_ftp_status(void) {
    return (IzModFtpStatus){.received=atomic_load(&received),.clients=atomic_load(&clients),
        .running=atomic_load(&running),.finished=atomic_load(&finished),.transferring=atomic_load(&transferring)};
}
void iz_mod_ftp_close(void) {
#ifdef __SWITCH__
    if (!active) return;
    iz_mod_ftp_stop_request(); threadWaitForExit(&worker); threadClose(&worker);
    if (restore_sleep) appletSetAutoSleepDisabled(false);
    restore_sleep = active = false; iz_network_release();
#endif
}
