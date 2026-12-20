// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum { IZ_MOD_FTP_PORT = 1425 };
typedef struct { uint64_t received; unsigned clients; bool running, finished, transferring; } IzModFtpStatus;
// Shared ownership with the existing HTTP receiver, on the main thread only.
bool iz_network_acquire(void);
void iz_network_release(void);
// NULL atmosphere selects the game-local IPS inbox only. Read paths after close.
unsigned iz_ips_ftp_count(void);
const char *iz_ips_ftp_path(unsigned i);
bool iz_mod_ftp_start(const char *data, const char *atmosphere, char *address, size_t room);
void iz_mod_ftp_stop_request(void);
IzModFtpStatus iz_mod_ftp_status(void);
void iz_mod_ftp_close(void);
// Portable service entry points for the protocol tests. Call run after open.
bool iz_mod_ftp_open(const char *data, const char *atmosphere, uint32_t ipv4, uint16_t port);
void iz_mod_ftp_run(void *unused);
