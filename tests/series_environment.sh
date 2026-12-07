#!/usr/bin/env bash
set -eu
project=$(cd "$(dirname "$0")/.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cd "$scratch"
cat > check.cpp <<'CPP'
#include "environment.h"
#include <cassert>
#include <string>
static std::string read(const char *path) {
    FILE *dest = tmpfile(); assert(dest);
    iz_environment_config(dest, path, 0x0100111122223000ull);
    rewind(dest);
    std::string text;
    char line[256];
    while (fgets(line,sizeof line,dest)) text += line;
    fclose(dest);
    return text;
}
int main() {
    assert(read("missing.ini").find("LayeredFS on. Homebrew Menu button R.") != std::string::npos);
    FILE *f=fopen("on-card.ini","wb"); assert(f);
    fputs("[layeredfs]\r\nenabled = 0 ; next startup\r\n[hbloader]\noverride_key=ZR\noverride_key=!L\n"
          "[game.0100111122223000]\nattach=true\n",f); fclose(f);
    auto text=read("on-card.ini");
    assert(text.find("LayeredFS off. Homebrew Menu button ZR.") != text.npos);
    assert(text.find("program's attach override: on") != text.npos && text.find("1 invalid") != text.npos);
    assert(read(".").find("unknown") != text.npos);
}
CPP
c++ -std=c++17 -Wall -Wextra -Werror -I"$project/src/layered" check.cpp "$project/src/layered/environment.cpp" "$project/src/layered/kaihen_config/config.cpp" -o check
./check
cc -std=gnu11 -Wall -Wextra -Werror -I"$project/src" "$project/tests/foreground_recovery.c" -o retry
./retry
echo 'Live environment display and separate on-card settings passed.'
