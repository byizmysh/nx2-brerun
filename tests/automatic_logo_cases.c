// Run through the actual LFS preview, including its initial pick and all
// metadata published after the final choice. The original request is immutable.
static void logo_cases(void) {
    try_logo=true;module_ready=layered_ready=memory_fits=true;
    LfsGame game={.home="fixture",.saves="sdmc:/fixture/a",.sdsaves=1,.standin=1,
        .kind=2,.title=guest_id,.name="Sample",.mode=MODE_AUTO,.prefer_running=true};
    LfsPreview preview;
    game_stack=512;game_srs=2048;
    lfs_n=3;lfs_ids[0]=choice;lfs_ids[1]=guest_id;lfs_ids[2]=alternative;
    current_logo=BR_LOGO_MANUAL;alt_logo=BR_LOGO_AUTO;alt_fit=IZ_DONOR_MEMORY_FITS;
#define CHECK_PICK(title_id) do { \
    cache_reads=resource_checks=0; \
    assert(lfs_preview_impl(&game,&preview)==0); \
    if(preview.donor!=(title_id)) fprintf(stderr,"at %d got %llx expected %llx\n",__LINE__, \
        (unsigned long long)preview.donor,(unsigned long long)(title_id)); \
    assert(preview.donor==(title_id)); \
    assert(preview.sdsaves==game.sdsaves && !preview.card_out && !preview.self); \
    assert(preview.startup_user.logo==((title_id)==choice ? current_logo:alt_logo)); \
    assert(!strcmp(preview.name,(title_id)==choice ? "Original" : "Alternative")); \
} while(0)
    CHECK_PICK(alternative);
    assert(game.chosen==0 && game.mode==MODE_AUTO);
    game_stack=game_srs=0;CHECK_PICK(choice);assert(!cache_reads);
    game_stack=512;game_srs=2048;
    game.kind=3; CHECK_PICK(alternative); game.kind=2;
    game.mode=MODE_CURRENT; CHECK_PICK(choice); assert(!cache_reads);
    game.mode=MODE_TITLE;game.chosen=choice;game.prefer_running=false;CHECK_PICK(choice);assert(!cache_reads);
    game.prefer_running=true;CHECK_PICK(alternative);
    game.mode=MODE_RANDOM;CHECK_PICK(choice);assert(!cache_reads);
    game.mode=MODE_AUTO;game.prefer_running=true;
    game.fallback_donor=choice;CHECK_PICK(choice);assert(!cache_reads);game.fallback_donor=0;
    current_logo=BR_LOGO_AUTO;CHECK_PICK(choice);assert(!cache_reads);
    current_logo=BR_LOGO_UNKNOWN;CHECK_PICK(choice);assert(!cache_reads);
    current_logo=BR_LOGO_MANUAL;
    for(int m=0;m<2;m++){alt_logo=m ? BR_LOGO_MANUAL : BR_LOGO_UNKNOWN;CHECK_PICK(choice);}
    alt_logo=BR_LOGO_AUTO;
    for(int i=0;i<2;++i){alt_fit=i; CHECK_PICK(choice);}
    alt_fit=IZ_DONOR_MEMORY_FITS;
    bool *failures[]={&unavailable,&missing_services,&cache_error,&slow,&bad_family,&changed};
    for(size_t i=0;i<sizeof failures/sizeof *failures;i++){
        *failures[i]=true;CHECK_PICK(choice);*failures[i]=false;
    }
    game.sdsaves=0;
    need_save=need_journal=0;CHECK_PICK(choice);assert(!cache_reads);
    need_save=100;need_journal=20;
    bad_save=true;CHECK_PICK(choice);bad_save=false;
    short_save=true;CHECK_PICK(choice);short_save=false;
    CHECK_PICK(alternative);
    game.sdsaves=1;
    lfs_ids[2]=edition_home;CHECK_PICK(edition_home);
    lfs_n=512;
    for(int i=2;i<lfs_n;i++) lfs_ids[i]=alternative+(u64)i*4096;
    alt_fit=0;CHECK_PICK(choice);
    assert(resource_checks>0 && resource_checks<=2);
    cache_error=true;CHECK_PICK(choice);assert(cache_reads>0 && cache_reads<=16);
    cache_error=false;
    remove("fixture/control.nacp");
    CHECK_PICK(choice);assert(!cache_reads);
    puts("PASS Switch 2 automatic logo conflict resolution, explicit and random choices, save route, editions, bounds and stale metadata.");
#undef CHECK_PICK
}
