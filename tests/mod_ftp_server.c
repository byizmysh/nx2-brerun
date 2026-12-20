// SPDX-License-Identifier: GPL-2.0-only
#include "mod_ftp.h"
#include <arpa/inet.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void *serve(void *p) { iz_mod_ftp_run(p); return NULL; }
int main(int argc, char **argv) {
    if (argc != 4 || !iz_mod_ftp_open(argv[1], strcmp(argv[2],"--ips")?argv[2]:NULL, inet_addr("127.0.0.1"), atoi(argv[3]))) return 2;
    pthread_t thread;
    if (pthread_create(&thread, NULL, serve, NULL)) return 3;
    puts("ready"); fflush(stdout);
    getchar(); iz_mod_ftp_stop_request(); pthread_join(thread,NULL);
    for(unsigned i=0;i<iz_ips_ftp_count();++i) puts(iz_ips_ftp_path(i));
    return iz_mod_ftp_status().finished ? 0 : 4;
}
