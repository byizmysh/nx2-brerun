// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
// Menus publish a request. Only the settings writer touches the card in play.
enum { IZ_IPS_LIMIT=32 };
// The loaded image (or its last complete log in the library), independent
// of the switch saved for the next launch.
typedef enum {
    IZ_IPS_UNKNOWN, IZ_IPS_OFF, IZ_IPS_APPLIED, IZ_IPS_MATCHED, IZ_IPS_WRONG_BUILD, IZ_IPS_WAITING
} IzIpsResult;
void iz_ips_begin(const char *data);
void iz_ips_report(void (*emit)(const char *, ...));
IzIpsResult iz_ips_result(int i);
int iz_ips_count(void);
const char *iz_ips_name(int i);
const char *iz_ips_build(int i);
bool iz_ips_on(int i);
bool iz_ips_applied(int i);
// Both overlay renderers keep the Off switch when the file is inactive.
static inline const char *iz_ips_live_value(int i) {
    if (iz_ips_result(i)==IZ_IPS_WAITING) return "RomFS pack off";
    const bool on=iz_ips_on(i);
    if (iz_ips_applied(i)!=on) return on?"On next launch":"Off next launch";
    if (!on) return 0;
    return iz_ips_result(i)==IZ_IPS_MATCHED?"Already matched":"Applied";
}
bool iz_ips_busy(int i);
bool iz_ips_failed(int i);
bool iz_ips_request(int i);
int iz_ips_flush(void);
unsigned iz_ips_revision(void);
#ifndef IZ_IPS_ENGINE
int iz_ips_library(const char *data);
int iz_ips_packs(void);
const char *iz_ips_pack(unsigned i);
const char *iz_ips_linked(int i);
bool iz_ips_follow(int i, const char *name);
int iz_ips_list(const char *folder);
const char *iz_ips_source(int i,bool *dir);
bool iz_ips_import(const char *data,const char *path,char *msg,unsigned room);
#endif
#ifdef __cplusplus
}
#endif
