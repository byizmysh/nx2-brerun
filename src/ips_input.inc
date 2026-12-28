static void ips_work(const Browser *b,const char *self) {
    char data[704];
    const unsigned cursor=ips_menu.cursor;
    ips_menu.failed=false;ips_menu.message[0]=0;
    if(ips_menu.action==IPS_BROWSE) {
        int n=iz_ips_list(ips_menu.folder);
        ips_menu.count=n<0?0:(unsigned)n;
        if(n<0) {
            ips_menu.failed=true;
            strcpy(ips_menu.message,"Cannot list this folder. Check the SD card and folder size.");
        }
    } else if(!b->options_game.title_id || !iz_app_data_prepare(self) ||
              !iz_game_data_path(self,b->options_game.title_id,data,sizeof data) || !iz_game_layout_prepare(data)) {
        ips_menu.failed=true;ips_menu.browsing=false;ips_menu.count=0;
        strcpy(ips_menu.message,"Could not open the game's data folder.");
    } else {
        strcpy(ips_menu.data,data);
        if (ips_menu.action==IPS_PACKS) {
            int n=iz_ips_packs();
            const char *linked=iz_ips_linked((int)cursor-IPS_IMPORT_ROWS);
            if(n<0 || (!n && !*linked)) {
                ips_menu.failed=true;
                strcpy(ips_menu.message,n<0 ? "Could not read the mod list. Check storage and recovery." :
                    "No local RomFS packs found. Use a folder name up to 70 bytes.");
            } else {
                ips_menu.packs=(unsigned)n;
                ips_menu.which=0;
                for(int j=0;j<n;++j) if(!strcmp(linked,iz_ips_pack((unsigned)j))) ips_menu.which=(unsigned)j+1;
                ips_menu.linking=true;
            }
            return;
        } else if (ips_menu.action==IPS_BIND) {
            int i=(int)cursor-IPS_IMPORT_ROWS;
            const char *pack=ips_menu.which ? iz_ips_pack(ips_menu.which-1) : "";
            ips_menu.failed=(!ips_menu.which && !*iz_ips_linked(i)) ? false :
                (ips_menu.which && !*pack) || !iz_ips_follow(i,pack);
            ips_menu.linking=false;
            strcpy(ips_menu.message,ips_menu.failed ? "Could not change the link. Refresh and check the files." :
                ips_menu.which ? "Linked. Use Mods to turn the pack on or off." : "Independent patch. Review its On / Off setting.");
        } else if(ips_menu.action==IPS_RECEIVED) {
            const unsigned total=iz_ips_ftp_count();
            unsigned added=0;
            char why[192]="",reason[192]="";
            for(unsigned i=0;i<total;++i) {
                if(iz_ips_library(data)!=0) {
                    if(!*why) strcpy(why,"Check the patch folder or the 32-patch limit.");
                    break;
                }
                if(iz_ips_import(data,iz_ips_ftp_path(i),reason,sizeof reason)) ++added;
                else if(!*why) strcpy(why,reason);
            }
            ips_menu.failed=added!=total || ips_menu.status.finished;
            if(added!=total) snprintf(ips_menu.message,sizeof ips_menu.message,"%u/%u imported. %.144s",added,total,why);
            else if(ips_menu.status.finished) strcpy(ips_menu.message,"FTP stopped unexpectedly. Check the patches below.");
            else if(total) snprintf(ips_menu.message,sizeof ips_menu.message,"Imported %u. Select a patch to enable it.",added);
            else strcpy(ips_menu.message,"No complete files received.");
            ips_menu.action=IPS_SCAN;
        } else if(ips_menu.action==IPS_COPY) {
            if(!iz_ips_import(data,ips_menu.path,ips_menu.message,sizeof ips_menu.message)) {
                ips_menu.failed=true;
                return;
            }
            ips_menu.browsing=false;ips_menu.cursor=0;
        } else if(ips_menu.action==IPS_CHANGE) {
            ips_menu.failed=cursor<IPS_IMPORT_ROWS || !iz_ips_request((int)cursor-IPS_IMPORT_ROWS) || iz_ips_flush()!=1;
            strcpy(ips_menu.message,ips_menu.failed?"Check conflicting patches, changed files or pending recovery.":"Saved for the next matching Direct launch.");
        }
        int result=iz_ips_library(data);
        ips_menu.count=(unsigned)iz_ips_count();
        if(result) {
            ips_menu.failed=true;
            strcpy(ips_menu.message,result<0?"Could not read the patch folder.":"Only the first 32 valid patches are shown.");
        }
    }
    if(ips_menu.cursor>=ips_menu.count+(ips_menu.browsing?0:IPS_IMPORT_ROWS)) ips_menu.cursor=0;
}
static void open_ips(Browser *b,const char *self) {
    b->content_return=b->dialog;
    memset(&ips_menu,0,sizeof ips_menu);
    start_layered_work(b,self,LAYERED_IPS);
}
static bool ips_input(Browser *b,const char *self,u64 keys) {
    if (b->ips_ftp) {
        const IzModFtpStatus s=iz_mod_ftp_status();
        const unsigned done=iz_ips_ftp_count();
        bool changed=done!=ips_menu.completed || s.transferring!=ips_menu.status.transferring ||
                     s.clients!=ips_menu.status.clients || s.received/1024!=ips_menu.status.received/1024;
        ips_menu.status=s;
        ips_menu.completed=done;
        if (!(keys&HidNpadButton_B) && !s.finished) return changed;
        iz_mod_ftp_close();
        b->ips_ftp=false;
        ips_menu.action=IPS_RECEIVED;
        start_layered_work(b,self,LAYERED_IPS);
        return true;
    }
    if(ips_menu.linking) {
        const unsigned count=ips_menu.packs+1;
        if(keys&HidNpadButton_B) ips_menu.linking=false;
        else if(keys & (grid_up|grid_down|HidNpadButton_L|HidNpadButton_R)) {
            const unsigned step=(keys&(HidNpadButton_L|HidNpadButton_R)) && count>8 ? 8:1;
            ips_menu.which=(ips_menu.which+((keys&(grid_up|HidNpadButton_L))?count-step:step))%count;
        } else if(keys==HidNpadButton_A) {
            ips_menu.action=IPS_BIND;
            start_layered_work(b,self,LAYERED_IPS);
        } else return false;
        return true;
    }
    if (!ips_menu.browsing && ips_menu.cursor>=IPS_IMPORT_ROWS &&
        ips_menu.cursor-IPS_IMPORT_ROWS<ips_menu.count) {
        const int i=(int)ips_menu.cursor-IPS_IMPORT_ROWS;
        if (keys==HidNpadButton_Y || (keys==HidNpadButton_A && *iz_ips_linked(i))) {
            if (!iz_ips_on(i) && !*iz_ips_linked(i)) {
                strcpy(ips_menu.message,"Turn this patch on first, then press Y to link a mod.");
                ips_menu.failed=false;
            } else {
                ips_menu.action=IPS_PACKS;
                start_layered_work(b,self,LAYERED_IPS);
            }
            return true;
        }
    }
    const unsigned count=ips_menu.count+(ips_menu.browsing?0:IPS_IMPORT_ROWS);
    if(keys&HidNpadButton_B) {
        if(!ips_menu.browsing) {
#ifdef BR_CARD_UI
            unsigned enabled=0,mismatch=0;
            for(unsigned i=0;i<ips_menu.count;++i) {
                enabled+=iz_ips_on(i);
                mismatch+=iz_ips_on(i) && iz_ips_result(i)==IZ_IPS_WRONG_BUILD;
            }
            if(ips_menu.failed) strcpy(b->content_tags.ips,"Check patches");
            else if(mismatch) snprintf(b->content_tags.ips,64,"%u on · %u mismatched last run",enabled,mismatch);
            else snprintf(b->content_tags.ips,64,"%u enabled",enabled);
#endif
            b->dialog=b->content_return;return true;
        }
        if(!ips_menu.level) {
            ips_menu.browsing=false;ips_menu.cursor=0;ips_menu.action=IPS_SCAN;
        } else {
            char *slash=strrchr(ips_menu.folder,'/');
            slash[slash==ips_menu.folder+5]=0;
            ips_menu.cursor=ips_menu.return_row[--ips_menu.level];ips_menu.action=IPS_BROWSE;
        }
    } else if(count && (keys&(grid_up|grid_down|HidNpadButton_L|HidNpadButton_R))) {
        const unsigned step=(keys&(HidNpadButton_L|HidNpadButton_R)) && count>8 ? 8:1;
        ips_menu.cursor=(ips_menu.cursor+((keys&(grid_up|HidNpadButton_L))?count-step:step))%count;
        ips_menu.message[0]=0;ips_menu.failed=false;
        return true;
    } else if(keys==HidNpadButton_X) {
        ips_menu.action=ips_menu.browsing?IPS_BROWSE:IPS_SCAN;
    } else if(count && keys==HidNpadButton_A) {
        if(ips_menu.browsing) {
            bool folder=false;
            const char *name=iz_ips_source((int)ips_menu.cursor,&folder);
            if(!name) return true;
            int n=snprintf(ips_menu.path,sizeof ips_menu.path,"%s%s%s",ips_menu.folder,ips_menu.level?"/":"",name);
            if(n<0 || (size_t)n>=sizeof ips_menu.path || (folder && ((size_t)n>=sizeof ips_menu.folder || ips_menu.level>=32))) {
                strcpy(ips_menu.message,"This path is too long.");ips_menu.failed=true;return true;
            }
            if(folder) {
                ips_menu.return_row[ips_menu.level++]=ips_menu.cursor;ips_menu.cursor=0;
                strcpy(ips_menu.folder,ips_menu.path);ips_menu.action=IPS_BROWSE;
            } else ips_menu.action=IPS_COPY;
        } else if(!ips_menu.cursor) {
            strcpy(ips_menu.folder,"sdmc:/");ips_menu.level=0;ips_menu.browsing=true;ips_menu.action=IPS_BROWSE;
        } else if(ips_menu.cursor==1) {
            ips_menu.status=(IzModFtpStatus){0};
            ips_menu.completed=0;
            b->ips_ftp=*ips_menu.data && iz_mod_ftp_start(ips_menu.data,NULL,ips_menu.address,sizeof ips_menu.address);
            if(!b->ips_ftp) {
                ips_menu.failed=true;
                strcpy(ips_menu.message,"Cannot start FTP. Check Wi-Fi, port 1425 and the SD card.");
            }
            return true;
        } else ips_menu.action=IPS_CHANGE;
    } else return false;
    start_layered_work(b,self,LAYERED_IPS);
    return true;
}
