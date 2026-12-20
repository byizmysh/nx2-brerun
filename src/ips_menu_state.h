#pragma once
// SD / FTP import and game-local Direct switches use the existing content worker.
enum { IPS_IMPORT_ROWS=2 };
static struct {
    enum { IPS_SCAN, IPS_BROWSE, IPS_COPY, IPS_CHANGE, IPS_RECEIVED, IPS_PACKS, IPS_BIND } action;
    IzModFtpStatus status;
    unsigned completed;
    char data[704],address[48];
    bool browsing,failed,linking;
    unsigned packs,which;
    unsigned count,cursor,level,return_row[32];
    char folder[704],path[768],message[192];
} ips_menu;
