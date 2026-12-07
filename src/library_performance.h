#pragma once

// Record only aggregate timings on the hardware-test build. The UI never opens
// a report while navigating. A new report is written once when the menu exits.
#ifdef IZ_BRERUN_TEST_INSTALL
typedef struct {
    uint64_t count, total_us, max_us, over_33ms, over_50ms, over_100ms;
} IzFrameTimes;

typedef struct {
    IzFrameTimes before_draw, draw, present, key_to_present, controller_poll;
    uint64_t superseded, undrawn;
} IzNavigationTimes;

static void iz_frame_sample(IzFrameTimes *times, uint64_t ns) {
    const uint64_t us = ns / 1000;
    ++times->count;
    times->total_us += us;
    if (us > times->max_us) times->max_us = us;
    times->over_33ms += ns > 33333333;
    times->over_50ms += ns > 50000000;
    times->over_100ms += ns > 100000000;
}

static void iz_navigation_sample(IzNavigationTimes *times, uint64_t input, uint64_t acquiring, uint64_t drawing,
                                 uint64_t drawn, uint64_t presented) {
    iz_frame_sample(&times->before_draw, acquiring-input);
    iz_frame_sample(&times->draw, drawn-drawing);
    iz_frame_sample(&times->present, (drawing-acquiring)+(presented-drawn));
    iz_frame_sample(&times->key_to_present, presented-input);
}

static void iz_write_frame_times(FILE *file, const char *name, const IzFrameTimes *times) {
    if (!times->count) return;
    fprintf(file, "%s %llu %llu %llu %llu %llu %llu\n", name, (unsigned long long)times->count,
            (unsigned long long)(times->total_us/times->count), (unsigned long long)times->max_us,
            (unsigned long long)times->over_33ms, (unsigned long long)times->over_50ms,
            (unsigned long long)times->over_100ms);
}

static void iz_navigation_report(const IzNavigationTimes *times, const char *self) {
    if (!times->key_to_present.count && !times->superseded && !times->undrawn && !times->controller_poll.count) return;
    char path[704];
    if (!iz_app_data_path(self,"card-navigation.txt",path,sizeof path)) return;
    FILE *file = fopen(path,"w");
    if (!file) return;
    fprintf(file,"BreRun %s\nphase samples mean_us max_us over_33ms over_50ms over_100ms\n",IZ_NUP_VERSION);
    iz_write_frame_times(file,"before_draw",&times->before_draw);
    iz_write_frame_times(file,"draw",&times->draw);
    iz_write_frame_times(file,"present",&times->present);
    iz_write_frame_times(file,"input_to_framebuffer_end",&times->key_to_present);
    iz_write_frame_times(file,"active_controller_poll_interval",&times->controller_poll);
    if (times->superseded || times->undrawn)
        fprintf(file,"navigation_inputs_superseded %llu\nnavigation_inputs_undrawn %llu\n",
                (unsigned long long)times->superseded,(unsigned long long)times->undrawn);
    fclose(file);
}
#endif
