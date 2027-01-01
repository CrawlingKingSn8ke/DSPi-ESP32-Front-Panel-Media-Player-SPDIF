// Included inside PanelRuntime, after the guarded stop helper.
namespace NativeOutputLinks {
using namespace PanelOutputLinks;
static Table pageTable{};
static Entry baseline{},draft{};
static Topology draftTopology{};
static uint32_t draftGeneration=0;
static uint8_t slot=0xff,activePreset=0xff,first=0xff,second=0xff;
static bool removeArmed=false,applyArmed=false;
static char device[17]{};

static bool read(unsigned index,Entry &entry){
  return index<Slots&&nativeOutputLinkRead(0x0e10,index,entry.bytes,sizeof entry.bytes);
}
static bool readTable(Table &table){
  for(unsigned i=0;i<Slots;++i)if(!read(i,table.entries[i]))return false;
  return true;
}
static bool topology(Topology &out){
  if(!nativeOutputLinksAvailable()||!model.map.outputs||model.map.outputs>8)return false;
  out={model.map.inputs,model.map.outputs,0};
  for(unsigned i=0;i<out.outputs;++i){
    uint8_t enabled=0;
    if(!nativeOutputLinkRead(0x0520,i,&enabled,1)||enabled>1)return false;
    if(enabled)out.enabled|=uint8_t(1u<<i);
  }
  return true;
}
static bool touches(uint16_t outputs){
  if(!nativeOutputLinksAvailable())return false;
  Table live{};
  if(mediaPlayerPoc.active()||!networkMediaGuardQuiet()||!readTable(live))return true;
  const Topology known{model.map.inputs,model.map.outputs,0};
  for(unsigned i=0;i<known.outputs;++i)
    if((outputs&(1u<<i))&&copyTouchesLink(known,live,i))return true;
  return false;
}
static bool open(){
  if(mediaPlayerPoc.active()||!networkMediaGuardQuiet()){showToast("Stop music first");return true;}
  if(!nativeOutputLinksAvailable()||!readTable(pageTable)){showToast("Links unavailable - retry");return true;}
  enterPage(PAGE_CHANNEL_LINKS);return true;
}
static bool edit(uint8_t index){
  if(index>=Slots){enterPage(PAGE_OUTPUTS);return true;}
  if(!topology(draftTopology)||!read(index,baseline)){showToast("Links unavailable - retry");return true;}
  if(baseline.channels()&&!simplePair(draftTopology,baseline)){
    showToast("Complex link - edit in Console");return true;
  }
  first=second=0xff;
  if(baseline.channels()){
    for(unsigned i=0;i<draftTopology.outputs;++i)if(baseline.channels()&outputBit(draftTopology,i)){
      if(first==0xff)first=i;else second=i;
    }
  }else{
    first=nextEnabled(draftTopology,0xff,0xff);
    second=nextEnabled(draftTopology,first,first);
  }
  if(first==0xff||second==0xff){showToast("Need two enabled outputs");return true;}
  if(!nativeOutputLinkRead(0x0214,0,&activePreset,1)){showToast("Preset unavailable");return true;}
  slot=index;draftGeneration=generation;
  memcpy(device,directPagedStatus.serial,sizeof device);
  draft=baseline.channels()?baseline:makePair(draftTopology,first,second);
  removeArmed=applyArmed=false;
  enterPage(PAGE_CHANNEL_LINK_EDIT);return true;
}
static void syncPair(){
  const auto mask=uint16_t(outputBit(draftTopology,first)|outputBit(draftTopology,second));
  draft.bytes[0]=uint8_t(mask);draft.bytes[1]=uint8_t(mask>>8);
}
static void changeMode(uint8_t bit){
  if(!(draft.bytes[2]&bit)){draft.bytes[2]|=bit;draft.bytes[3]|=bit;}
  else if(draft.bytes[3]&bit)draft.bytes[3]&=~bit;
  else draft.bytes[2]&=~bit;
}
static String mode(uint8_t bit){
  return !(draft.bytes[2]&bit)?"Off":(draft.bytes[3]&bit)?"Keep Difference":"Same Value";
}
static bool pick(uint8_t row){
  if(row>=9){removeArmed=applyArmed=false;enterPage(PAGE_CHANNEL_LINKS);return true;}
  if(row<7){
    removeArmed=applyArmed=false;
    switch(row){
      case 0:first=nextEnabled(draftTopology,first,second);syncPair();break;
      case 1:second=nextEnabled(draftTopology,second,first);syncPair();break;
      case 2:draft.bytes[2]^=Eq;draft.bytes[4]=(draft.bytes[2]&Eq)?0xff:0;draft.bytes[5]=(draft.bytes[2]&Eq)?0x0f:0;break;
      case 3:draft.bytes[2]^=Crossover;break;
      case 4:changeMode(Gain);break;
      case 5:changeMode(Delay);break;
      case 6:draft.bytes[2]^=Mute;break;
    }
    drawMenu();return true;
  }
  if(row==7&&!draft.bytes[2]){showToast("Choose linked settings");return true;}
  if(row==8&&!baseline.channels()){showToast("No link to remove");return true;}
  if(row==7&&!applyArmed){applyArmed=true;removeArmed=false;showToast("Next edit can align peers");drawMenu();return true;}
  if(row==8&&!removeArmed){removeArmed=true;applyArmed=false;showToast("Press again to unlink");drawMenu();return true;}
  removeArmed=applyArmed=false;
  if(!guardedStop()){showToast("Music stop pending - retry");return true;}
  Topology live{};
  uint8_t active=0xff;
  if(slot>=Slots||draftGeneration!=generation||strcmp(device,directPagedStatus.serial)||
     !topology(live)||!nativeOutputLinkRead(0x0214,0,&active,1)||active!=activePreset||
     live.inputs!=draftTopology.inputs||live.outputs!=draftTopology.outputs||
     live.enabled!=draftTopology.enabled){
    showToast("DSPi changed - reopen link");return true;
  }
  const Entry intended=row==8?Entry{}:draft;
  const auto put=[&](unsigned i,const Entry &entry){
    uint8_t current=0xff;
    return draftGeneration==generation&&!strcmp(device,directPagedStatus.serial)&&
      nativeOutputLinkRead(0x0214,0,&current,1)&&current==activePreset&&
      nativeOutputLinkWrite(i,entry.bytes);
  };
  const auto result=commit(live,slot,baseline,intended,read,put);
  if(result==CommitResult::Applied){
    pageTable.entries[slot]=intended;
    enterPage(PAGE_CHANNEL_LINKS);
    showToast("Applied - save preset");
  }else{
    showToast(result==CommitResult::Conflict?"Link overlaps another group":
              result==CommitResult::Changed?"Link changed - reopen":
              result==CommitResult::ReadUnavailable?"Links unavailable - retry":"Link unconfirmed - reopen");
    if(result==CommitResult::Unconfirmed||result==CommitResult::Changed){
      slot=0xff;enterPage(PAGE_OUTPUTS);
    }
  }
  return true;
}
} // namespace NativeOutputLinks
