// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "release_check.h"

static struct {
    Thread thread;
    BrReleaseRequest request;
    char message[128];
    bool opened, running, network, confirm, installed;
    unsigned row;
    int phase;
    uint64_t mib;
} release_ui;
