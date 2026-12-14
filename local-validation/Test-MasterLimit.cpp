#include <assert.h>
#include <stdio.h>
#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/DspiProtocolProfile.h"

using namespace DspiProtocol;
struct Board {
  float master=-19.5f, saved=-30, queued=0;
  uint8_t mode=1, mute=0;
  unsigned writes=0, saves=0, waits=0;
  bool rejectMute=false, rejectRead=false, flashFails=false, lostAck=false;
  Profile profile{Layout::V38,{8,8,4,false}};

  bool read(uint16_t id, uint8_t size, uint8_t *out) {
    if(id==0x0550 && size==4 && !rejectRead) memcpy(out,&master,4);
    else if(id==0x0553 && size==4) memcpy(out,&saved,4);
    else if(id==0x0551 && size==1) out[0]=mode;
    else if(id==0x0561 && size==1) out[0]=mute;
    else return false;
    return true;
  }
  MasterLimitResult apply(float db) {
    return applyPagedMasterLimit(db,
      [&](uint16_t id,uint8_t n,uint8_t *out){return read(id,n,out);},
      [&](const CoreWrite &w){
        ++writes;
        return verifyCoreWrite(profile,w,3,[&](const CoreWrite &x) {
          const auto id=x.request.index|x.request.opcode;
          if(id==0x0561){if(rejectMute)return false;mute=x.bytes[0];}
          if(id==0x0551){assert(mute);mode=x.bytes[0];master=saved;}
          if(id==0x0550){assert(mute);master=coreVolumeReply(x.bytes);}
          return true;
        },[&](const WireRequest &r,uint8_t *out){return read(r.index|r.opcode,r.length,out);});
      },
      [&](const WireRequest &r){
        assert(!r.get && r.index==0x0500 && r.opcode==0x52 && !r.address && !r.length);
        assert(mute && !mode);
        ++saves; queued=master; return !lostAck;
      },
      [&](unsigned){
        ++waits;
        if(!flashFails && waits==2) saved=queued;
      });
  }
};

int main(){
  Board b;
  assert(b.apply(-25.5f)==MasterLimitResult::Saved);
  assert(!b.mode && !b.mute && b.master==-25.5f && b.saved==-25.5f && b.saves==1 && b.waits==2);
  Board busy; busy.rejectRead=true;
  assert(busy.apply(-28)==MasterLimitResult::Unavailable && busy.writes==0 && busy.saves==0);
  Board noMute; noMute.rejectMute=true;
  assert(noMute.apply(-28)==MasterLimitResult::MuteUnconfirmed && noMute.master==-19.5f && noMute.saves==0);
  Board badSave; badSave.flashFails=true;
  assert(badSave.apply(-28)==MasterLimitResult::SaveUnconfirmed && badSave.mute && badSave.saves==1);
  Board lost; lost.lostAck=true; lost.mute=1;
  assert(lost.apply(-28)==MasterLimitResult::Saved && lost.mute && lost.saves==1);
  assert(b.apply(1)==MasterLimitResult::Unavailable && b.saves==1);
  CommandGate gate;
  gate.acceptProbe(Probe::Paged); assert(gate.acceptPagedProfile(b.profile));
  assert(gate.admits({true,0x51,0,0x0500,1}));
  assert(gate.admits({true,0x53,0,0x0500,4}));
  assert(!gate.admits({true,0x52,0,0x0500,0}));
  assert(!gate.admits({true,0x53,1,0x0500,4}));
  puts("Master Limit: exact paged commands, guarded flash, verified readback and no save replay PASS");
}
