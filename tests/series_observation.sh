#!/usr/bin/env bash
set -eu
project=$(cd "$(dirname "$0")/.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cd "$scratch"
cat > check.c <<'C'
#include "layered/launch_observation.h"
#include <assert.h>
#include <string.h>
int main(void) {
    IzLaunchObservation a = {.valid=true,.hen_process=42,.protocol=14,.event={.process_id=3,.observed=9,.resumed=9,.published=7}};
    IzLaunchObservation b = a;
    assert(strstr(iz_match_launch_observation(77,&a,&b),"unconfirmed"));
    b.event.program_id=77;b.event.process_id=6;b.event.observed++;b.event.resumed++;
    assert(strstr(iz_match_launch_observation(77,&a,&b),"publication is unconfirmed"));
    b.event.published++; assert(strstr(iz_match_launch_observation(77,&a,&b),"published RomFS"));
    b.event.overlay_result=8; assert(strstr(iz_match_launch_observation(77,&a,&b),"RomFS error"));
    b.event.observed++; assert(strstr(iz_match_launch_observation(77,&a,&b),"does not identify"));
    b.event.observed--; b.hen_process++; assert(strstr(iz_match_launch_observation(77,&a,&b),"does not identify"));
    assert(strstr(iz_match_launch_observation(77,&a,0),"unconfirmed"));
}
C
cc -std=gnu11 -Wall -Wextra -Werror -I"$project/src" -ffunction-sections -fdata-sections check.c "$project/src/layered/launch_observation.c" -Wl,--gc-sections -o check
./check
echo 'Launch identity, counter drift, stale publication, process change and errors passed.'
