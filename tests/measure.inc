// Exercise the same trace and controls as the two production observers.
static void test_measure(void) {
    BrMenu m={.page=BR_HOME_PAGE,.row=BR_MEASURE,.mode=3,.open=true,.sidebar=true,.w=444,.h=720};
    assert(br_count(&m)==5);
    br_trace_begin(1,0);
    br_action(&m,false);
    assert(m.row==BR_START_TEST && br_count(&m)==2 && m.page==BR_TEST_PAGE);
    assert(br_hit(&m,60,BR_MENU_TOP+10)==BR_START_TEST);
    br_action(&m,false);
    assert(br_measure_running() && !m.open);
    br_trace_present(10);
    br_stream_read(10,2000,0);
    br_stream_shader(1);
    br_trace_present(35);
    br_measure_room(101,4);
    br_measure_pause(true);
    for (int i=1;i<=600;i++) br_trace_present(35+i*25);
    br_measure_room(1,1);
    br_stream_read(512,70000,0);
    br_measure_pause(false);
    br_trace_present(15060);
    br_trace_present(90000);
    BrMeasureView v;
    assert(br_measure_view(&v) && v.left==30);
    char tip[96],cell[32];
    br_measure_tip(&v,0,tip);
    assert(!strcmp(tip,"30 s left. Measuring live frames."));
    for (unsigned i=1;i<=1199;i++) br_trace_present(90000+i*25);
    assert(br_measure_view(&v) && !v.left && !br_measure_running());
    assert(v.latest.fps10==400 && v.latest.p95==25 && v.latest.frames==1200 && !v.before.frames);
    assert(v.latest.reads==1 && v.latest.us==2000 && v.latest.hits==1 && v.latest.ram==101 && v.latest.gpu==4);
    br_measure_request(true);
    br_trace_present(120000);
    br_measure_room(97,3);
    for (unsigned i=1;i<=750;i++) {
        br_trace_present(120000+i*40);
        if (i%50==0) br_measure_charge(120000+i*40,60000-i/5);
    }
    assert(br_measure_view(&v) && v.latest.p95==40 && v.before.p95==25);
    assert(v.latest.drain10==180 && !v.before.drain10);

    br_measure_tip(&v,1,tip); assert(strstr(tip,"3D resolution"));
    br_measure_tip(&v,0,tip); assert(strstr(tip,"another host"));
    BrMeasureView sample=v;
    sample.latest.gpu=7;
    br_measure_tip(&sample,0,tip); assert(!strcmp(tip,"P95 +15 ms. Check the same scene."));
    sample.latest.p95=19;
    br_measure_tip(&sample,0,tip); assert(!strcmp(tip,"P95 -6 ms. Keep settings."));
    sample.latest.errors=UINT64_MAX;
    br_measure_tip(&sample,0,tip);
    assert(!strcmp(tip,"18446744073709551615 read errors. Check storage."));
    const char *expected[]={"40.0","25 ms","100 MiB","3 MiB","2.0 ms","0","100%","--"};
    for (unsigned i=0;i<8;++i) {
        bv_measure_cell(cell,sizeof cell,&v.before,i);
        assert(!strcmp(cell,expected[i]));
    }
    bv_measure_cell(cell,sizeof cell,&v.latest,7); assert(!strcmp(cell,"~18.0%/h"));
    bv_measure_cell(cell,3,&v.latest,7); assert(!strcmp(cell,"~1"));
    br_measure_request(true);
    br_trace_present(151000);
    br_measure_pause(true);
    br_measure_request(false);
    assert(!br_measure_running() && br_measure_view(&v) && !v.left);
    br_trace_present(151010);
    br_back(&m);
    assert(m.row==BR_MEASURE);
    // Fast Fusion kept presenting at 60 Hz under the open Switch 2 menu.
    // Reopen just before 30 s, then leave the menu up for another 40 s.
    br_trace_begin(1,0);
    br_measure_request(true);
    br_trace_present(1);
    char log[256];
    assert(br_trace_sample(log,sizeof log,1,0,0) && strstr(log,"[measure] started"));
    br_keys.heartbeat=1;
    for(unsigned i=1;i<=4200;i++) {
        uint64_t now=1+i*1000/60;
        br_trace_present(now);
        br_keys.state.open=i>=1750;
        BrMenu frame=br_menu_frame(now*1000000,true,1920,1080,true);
        if(i==1750) {
            assert(frame.open && br_measure_running() && br_measure_badge()==1);
            assert(br_measure_view(&v) && v.latest.frames==i && v.latest.fps10==600);
        }
        if(i==1800) {
            assert(frame.open && !br_measure_running() && br_measure_badge()==31);
            assert(br_trace_sample(log,sizeof log,now,0,0) && strstr(log,"30000 ms, 1800 frames, 60.0 FPS"));
        }
    }
    assert(!br_measure_badge() && br_measure_ready() && br_measure_view(&v) && v.latest.frames==1800);
    br_measure_request(true);
    br_trace_present(71000);
    for(unsigned i=1;i<=250;i++) br_trace_present(71000+i*20);
    br_measure_request(false);
    assert(br_measure_view(&v) && v.latest.elapsed==5000 && v.latest.fps10==500);
    assert(v.before.frames==1800 && v.before.fps10==600);
    br_keys.state.open=false;
    br_trace_begin(151011,1);
    assert(!br_measure_ready() && br_measure_view(&v) && !v.before.frames && !v.latest.frames);
    puts("PASS 60 Hz game under open menu, live results, 30 s finish, 5 s early finish and session reset");
}
