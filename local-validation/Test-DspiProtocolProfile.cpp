#include <cstdio>
#include <vector>
#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/DspiProtocolProfile.h"
#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/DspiPanelPagedAudio.h"

using namespace DspiProtocol;
static unsigned failures, checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (false)

int main() {
  {
    const PanelControls::ChannelMap map{8,8,4,true};
    PanelControlMenus::Frame pin;
    pin.request=0x7d;pin.value=3;pin.length=1;
    auto reply=exchangePagedPanelAudio(map,pin,[&](const WireRequest&r,const uint8_t*){
      CHECK(r.get&&r.index==0x0400&&r.opcode==0x11&&r.address==3&&r.length==1);
      return PanelControlMenus::Reply{PanelControlMenus::WireStatus::Ok,1,{9}};
    });
    CHECK(reply.status==PanelControlMenus::WireStatus::Ok&&reply.bytes[0]==9);
    pin.value=4; // Not a fifth, legacy PDM output.
    CHECK(exchangePagedPanelAudio(map,pin,[&](const WireRequest&,const uint8_t*){
      CHECK(false);return PanelControlMenus::Reply{};
    }).status==PanelControlMenus::WireStatus::Rejected);
  }
  {
    Profile p{};p.layout=Layout::V38;p.channels={8,8,4,false};
    CoreStatus live{};live.valid=true;live.userDb=-40;live.source=7;
    uint8_t frame[39]{};frame[16]=0x34;frame[17]=0x12;frame[38]=2;
    CHECK(mergePagedMeters(p,frame,39,live)&&live.peaks[8]==0x1234&&live.activeInputs==2&&live.userDb==-40&&live.source==7);
    frame[38]=9;frame[16]=0;
    CHECK(!mergePagedMeters(p,frame,39,live)&&live.peaks[8]==0x1234);
  }
  {
    const PanelControls::ChannelMap m{8,8,4,true};
    const uint8_t cfg[]={3,1,0xff,0,10,0,120,0,24,1,0,0};
    const uint8_t on[]={1};
    CHECK(pagedLinkRuntimeAllowed(m,{false,0x20,0,0x0902,12},cfg));
    CHECK(pagedLinkRuntimeAllowed(m,{true,0x23,7,0x0902,82},nullptr));
    CHECK(pagedLinkRuntimeAllowed(m,{true,0x24,64,0x0900,64},nullptr));
    CHECK(!pagedLinkRuntimeAllowed(m,{true,0x26,0,0x0900,656},nullptr));
    CHECK(pagedLinkRuntimeAllowed(m,{false,0x30,0,0x0702,1},on));
    CHECK(!pagedLinkRuntimeAllowed(m,{false,0x26,0,0x0d02,1},on));
    CHECK(!pagedLinkRuntimeAllowed(m,{false,0x20,0,0x0502,1},on));
  }
  {
    const uint8_t on[]={1},bad[]={2};
    CHECK(pagedRadioAllowed({true,0x30,0,0x0d00,68},nullptr));
    CHECK(pagedRadioAllowed({false,0x26,0,0x0d00,1},on));
    CHECK(!pagedRadioAllowed({false,0x26,0,0x0d00,1},bad));
    CHECK(!pagedRadioAllowed({false,0x21,0,0x0d00,1},on)); // USB-only credentials.
    CHECK(!pagedRadioAllowed({false,0x55,0,0x0d00,1},on)); // USB-only Bluetooth setup.
    CHECK(!pagedRadioAllowed({false,0x40,0,0x0d00,1},on)); // No remote control policy change.
  }
  {
    const PanelControls::ChannelMap map{8,8,4,true};
    WireRequest w{};
    CHECK(pagedEffectRequest(true,0x5b,0,4,w)&&w.index==0x0700&&w.opcode==0x31&&w.address==0);
    CHECK(pagedEffectRequest(false,0xa9,0,4,w)&&w.index==0x0800&&w.opcode==0x27);
    CHECK(pagedEffectRequest(false,0x81,0x0701,4,w)&&w.index==0x0700&&w.opcode==0x11&&w.address==7);
    uint8_t payload[4]{};
    PanelControls::putFloatLE(payload,-10);
    CHECK(pagedEffectAllowed(map,w,payload));
    w.address=8;CHECK(!pagedEffectAllowed(map,w,payload));
    CHECK(!pagedEffectRequest(false,0x81,0x8001,4,w));
    CHECK(!pagedEffectRequest(false,0x5a,0,1,w));
    CHECK(!pagedEffectRequest(false,0x1a,0,4,w));
    CHECK(pagedEffectRequest(true,0xbf,0,4,w)&&w.opcode==0x25);
  }
  {
    const PanelControls::ChannelMap map{8,8,4,true};
    const uint8_t config[]={3,1,3,0,10,0,120,0,24,0,0,0};
    CHECK(pagedSpectrumAllowed(map,{false,0x20,0,0x0900,12},config));
    CHECK(pagedSpectrumAllowed(map,{true,0x23,7,0x0900,82},nullptr));
    CHECK(!pagedSpectrumAllowed(map,{true,0x23,8,0x0900,82},nullptr));
    CHECK(!pagedSpectrumAllowed(map,{true,0x26,0,0x0900,82},nullptr));
    CHECK(!pagedSpectrumAllowed(map,{false,0x29,0,0x0900,0},nullptr));
    uint8_t other[12];memcpy(other,config,12);other[9]=1;
    CHECK(!pagedSpectrumAllowed(map,{false,0x20,0,0x0900,12},other));
  }
  {
    using namespace PanelControlMenus;
    const PanelControls::ChannelMap map{8,8,4,true};
    Frame frame;
    frame.request=0x43;frame.value=0x08a1;frame.length=4; // Out 1, XO 1, frequency.
    const uint8_t nativeBand[]={32,0,0,0,0,0,122,68,0,0,128,63,0,0,0,0};
    auto reply=exchangePagedPanelAudio(map,frame,[&](const WireRequest &req,const uint8_t *){
      CHECK(req.get&&req.index==0x0600&&req.opcode==0x10&&req.address==0x0814&&req.length==16);
      Reply out{WireStatus::Ok,16,{}};memcpy(out.bytes,nativeBand,16);return out;
    });
    CHECK(reply.status==WireStatus::Ok&&reply.size==4&&wireFloat(reply.bytes)==1000);
    frame.value=0x01a1;
    unsigned sent=0;
    auto count=[&](const WireRequest &,const uint8_t *){++sent;return Reply{};};
    CHECK(exchangePagedPanelAudio(map,frame,count).status==WireStatus::Rejected&&sent==0);
    frame.get=false;frame.request=0x70;frame.value=0x0103;frame.length=8;
    frame.bytes[0]=1;frame.bytes[1]=3;frame.bytes[2]=1;frame.bytes[3]=1;
    PanelControls::putFloatLE(frame.bytes+4,-6.0f);
    reply=exchangePagedPanelAudio(map,frame,[&](const WireRequest &req,const uint8_t *data){
      CHECK(!req.get&&req.index==0x0500&&req.opcode==0x10&&req.address==0x0103&&req.length==8);
      CHECK(data[0]==1&&data[1]==1&&data[2]==0&&data[3]==0&&wireFloat(data+4)==-6.0f);
      return Reply{WireStatus::Ok,0,{}};
    });
    CHECK(reply.status==WireStatus::Ok);
    frame.request=0x74;frame.value=8;frame.length=4;
    CHECK(exchangePagedPanelAudio(map,frame,count).status==WireStatus::Rejected&&sent==0);
  }
  uint8_t probe[] = {0x44,0x53,0x50,0x69,1,0,13,0,64,0,0,1,0,0,0,0};
  CHECK(classifyProbe(0, probe, 16) == Probe::Paged);
  CHECK(classifyProbe(0, probe, 15) == Probe::NotReady);
  CHECK(classifyProbe(0, nullptr, 16) == Probe::NotReady);
  CHECK(classifyProbe(2, nullptr, 0) == Probe::LegacyCandidate);
  CHECK(classifyProbe(2, probe, 16) == Probe::NotReady);
  CHECK(classifyProbe(1, nullptr, 0) == Probe::NotReady);
  CHECK(classifyProbe(0x17, nullptr, 0) == Probe::NotReady);
  probe[4] = 2;
  CHECK(classifyProbe(0, probe, 16) == Probe::Unsupported);
  probe[0] = 0;
  CHECK(classifyProbe(0, probe, 16) == Probe::NotReady);

  const uint8_t platform[] = {1,1,0x17,8,1,7,3};
  const uint8_t counts[] = {38,1,16,8,8,12,0x20,0x17,1,0,0x17,0,0,0,0,0};
  auto profile = beta3Profile(platform, sizeof platform, counts, sizeof counts);
  uint8_t slot = 0xff;
  CHECK(profile.layout == Layout::V38 && profile.meterBytes() == 39);
  CHECK(PanelControls::outputPinSlot(profile.channels, 7, slot) && slot == 3);
  const uint8_t platformSmall[] = {0,1,0x17,4,1,7,3};
  const uint8_t countsSmall[] = {38,0,6,4,2,12,0x20,0x17,1,0,0x17,0,0,0,0,0};
  CHECK(beta3Profile(platformSmall,7,countsSmall,16).meterBytes() == 19);
  CHECK(beta3Profile(platform,7,countsSmall,16).layout == Layout::Unknown);
  CHECK(beta3Profile(platform,7,counts,15).layout == Layout::Unknown);
  CHECK(beta3Profile(platform,6,counts,16).layout == Layout::Unknown);
  uint8_t wrong[16]; for (unsigned i=0;i<16;i++) wrong[i]=counts[i];
  wrong[0]=37;
  CHECK(beta3Profile(platform,7,wrong,16).layout == Layout::Unknown);
  wrong[0]=38; wrong[6]=0x94; wrong[7]=0x18;
  CHECK(beta3Profile(platform,7,wrong,16).layout == Layout::Unknown);

  // Final uses the same paged protocol major, but not the beta3 wire layout.
  const uint8_t finalPlatform[] = {1,1,0x17,8,1,7,0};
  const uint8_t finalHeader[] = {42,1,16,8,8,12,0x3c,0x16,1,0,0x17,0,0,0,0,0};
  auto final = identifyPagedProfile(finalPlatform,7,finalHeader,16);
  CHECK(final.layout == Layout::V42 && final.meterBytes() == 39 && final.directoryBytes() == 5);
  CHECK(!final.channels.writable);
  CHECK(identifyPagedProfile(platform,7,finalHeader,16).layout == Layout::Unknown);
  CHECK(identifyPagedProfile(finalPlatform,7,counts,16).layout == Layout::Unknown);
  CHECK(identifyPagedProfile(finalPlatform,7,finalHeader,15).layout == Layout::Unknown);
  uint8_t finalSmallPlatform[7], finalSmall[16];
  memcpy(finalSmallPlatform,finalPlatform,7); memcpy(finalSmall,finalHeader,16);
  finalSmallPlatform[0]=0; finalSmallPlatform[3]=4;
  finalSmall[1]=0; finalSmall[2]=6; finalSmall[3]=4; finalSmall[4]=2;
  CHECK(identifyPagedProfile(finalSmallPlatform,7,finalSmall,16).meterBytes()==19);
  CommandGate finalGate;
  finalGate.acceptProbe(Probe::Paged);
  CHECK(finalGate.acceptPagedProfile(final));
  CHECK(finalGate.admits({true,0x15,0,0x0200,5}));
  CHECK(!finalGate.admits({true,0x15,0,0x0200,7}));
  CHECK(!finalGate.admits({true,0x51,0,0x0500,1}));
  CHECK(!coreWriteAllowed(final,coreByteWrite(0x0551,0)));
  CHECK(!coreWriteAllowed(final,CoreWrite{{false,0x52,0,0x0500,0},{}}));
  CHECK(coreWriteAllowed(final,coreByteWrite(0x0310,9)));
  CHECK(!coreWriteAllowed(profile,coreByteWrite(0x0310,9)));
  CHECK(finalGate.admits({true,0x13,0,0x0300,4}) && !finalGate.admits({true,0x55,0,0x0d00,4}));
  CHECK(bridgeLayoutAllows(final,{true,0x40,0,0x0200,5692}));
  CHECK(!bridgeLayoutAllows(final,{true,0x40,0,0x0200,5920}));
  CHECK(!bridgeLayoutAllows(final,{false,0x52,0,0x0500,0}));
  CHECK(!bridgeLayoutAllows(final,{false,0x51,0,0x0500,1}));
  CHECK(!bridgeLayoutAllows(final,{false,0x49,0,0x0d00,2})); // USB-only
  CHECK(bridgeLayoutAllows(final,{true,0x10,11,0x0e00,24}));
  CHECK(!bridgeLayoutAllows(final,{true,0x10,12,0x0e00,24}));
  CHECK(!bridgeLayoutAllows(profile,{true,0x10,11,0x0e00,24}));
  CommandGate finalDiscovery;
  Profile discovered{};
  CHECK(discover(finalDiscovery,[&](const WireRequest &r,DiscoveryReply &reply){
    CHECK(r.get && finalDiscovery.admits(r));
    if(r.index==0x0100 && r.opcode==0x10){
      const uint8_t hi[16]={'D','S','P','i',1,0,14};
      memcpy(reply.data,hi,16);reply.length=16;
    } else if(r.index==0x0100 && r.opcode==0x20){
      memcpy(reply.data,finalPlatform,7);reply.length=7;
    } else if(r.index==0x0200 && r.opcode==0x40){
      memcpy(reply.data,finalHeader,16);reply.length=16;
    } else return false;
    return true;
  },&discovered,true)==DiscoveryResult::PagedV42 && discovered.layout==Layout::V42);
  const uint8_t finalDir[]={3,0,0,0,1};
  PresetDirectorySweep finalDirectory;
  finalDirectory.reset(final);
  PresetDirectory finalNames;
  uint8_t validName[32]={'T','V'};
  CHECK(finalDirectory.request().length==5 && finalDirectory.accept(finalDir,5,finalNames));
  CHECK(finalDirectory.request().address==0 && finalDirectory.accept(validName,32,finalNames));
  CHECK(finalDirectory.request().address==1 && finalDirectory.accept(validName,32,finalNames));
  CHECK(finalDirectory.request().length==5 && finalDirectory.accept(finalDir,5,finalNames));
  CHECK(finalNames.occupied(1) && finalNames.active==1 && !strcmp(finalNames.names[1],"TV"));
  const uint8_t sources[]={0x87,0x03,0x87,0x01}; // VBAN advertised, currently not selectable
  SourceOptions options{};
  CHECK(decodeFinalSourceOptions(sources,4,options) && options.valid==0x387 && options.selectable==0x187);
  CHECK(coreNextSource(7,1,options.selectable,9)==8 && coreNextSource(8,1,options.selectable,9)==0);
  const uint8_t malformedSources[]={0x87,0x01,0x87,0x03};
  CHECK(!decodeFinalSourceOptions(malformedSources,4,options));
  // A final preset load must not write a temporary master level into autosave.
  unsigned finalLoads=0, finalMutes=0;
  bool finalMuted=false;
  auto muteFinal=[&](bool on){++finalMutes;finalMuted=on;return true;};
  auto sendFinal=[&](uint8_t s){CHECK(s==2&&finalMuted);++finalLoads;return true;};
  auto confirmFinal=[](uint8_t s){return s==2;};
  CHECK(guardedFinalPresetLoad(2,-25,false,muteFinal,sendFinal,confirmFinal,
    [](uint8_t &recall,float &master){recall=4;master=-40;return true;}));
  CHECK(finalLoads==1 && finalMutes==3 && !finalMuted);
  CHECK(!guardedFinalPresetLoad(2,-25,false,muteFinal,sendFinal,confirmFinal,
    [](uint8_t &recall,float &master){recall=0;master=-40;return true;}));
  CHECK(finalLoads==2 && finalMuted); // Unexpected attenuation change never un-mutes.
  const uint8_t waiting[16]={8,0,0,0xff,1,0,0,0,0x40};
  const uint8_t committed[16]={0,0,0,0,2};
  const uint8_t unrelated[16]={0,0,0,0,1,0,0,0,0x80};
  const uint8_t failedSave[16]={0x20,0,1,0,1,0,0,0,0x40};
  CHECK(finalLimitSaveState(waiting,16,1)==MasterLimitResult::WaitingForSilence);
  CHECK(finalLimitSaveState(committed,16,1,true)==MasterLimitResult::Saved);
  CHECK(finalLimitSaveState(committed,16,1)==MasterLimitResult::Applied);
  CHECK(finalLimitSaveState(unrelated,16,1)==MasterLimitResult::Applied);
  CHECK(finalLimitSaveState(failedSave,16,1)==MasterLimitResult::AutosaveFailed);
  CHECK(finalLimitSaveState(nullptr,0,1)==MasterLimitResult::Applied);

  // EQ address belongs in wValue; Linkwitz Qp belongs in payload bytes 2/3.
  PagedWrite write{};
  const PanelControls::BandRecipe lt = {11,1,100,1,50,512};
  CHECK(!encodeBand(profile.channels,15,9,lt,48000,write));
  profile.channels.writable = true; // The caller has verified capability evidence.
  CHECK(encodeBand(profile.channels,15,9,lt,48000,write));
  const uint8_t band[] = {11,1,0,2,0,0,200,66,0,0,128,63,0,0,72,66};
  CHECK(write.commandId == 0x0610 && write.address == 0x0f09 && write.length == 16 &&
        !memcmp(write.payload,band,sizeof band));
  CHECK(!encodeBand(profile.channels,16,9,lt,48000,write));
  CHECK(!encodeBand(profile.channels,15,10,lt,48000,write));
  CHECK(encodeRoute(profile.channels,{3,7,true,true,-6},write));
  const uint8_t route[] = {1,1,0,0,0,0,192,192};
  CHECK(write.commandId == 0x0510 && write.address == 0x0307 && write.length == 8 &&
        !memcmp(write.payload,route,sizeof route));
  CHECK(!encodeRoute(profile.channels,{3,8,true,false,0},write));

  // The transmit admission layer must not let a caller forge the discovery
  // exception, or send an old opcode through a paged connection.
  CommandGate gate;
  const WireRequest probeRequest{true,0x10,0,0x0100,16};
  const WireRequest oldPlatform{true,0x7f,0,2,7};
  const WireRequest oldVolume{false,0xda,0,2,4};
  const WireRequest newVolume{false,0x60,0,0x0500,4};
  CHECK(gate.admits(probeRequest) && !gate.admits(oldVolume) && !gate.admits(newVolume));
  CHECK(!gate.admits({false,0x10,0,0x0100,16}));
  CHECK(!gate.admits({true,0x10,1,0x0100,16}));
  CHECK(!gate.admits({true,0x10,0,0x0100,0}));
  gate.acceptProbe(Probe::LegacyCandidate);
  CHECK(gate.admits(oldPlatform) && !gate.admits(oldVolume) && !gate.admits(newVolume));
  const uint8_t oldId[] = {1,1,0x16,9,1,6,0};
  CHECK(gate.acceptLegacyPlatform(oldId,7));
  CHECK(gate.admits(oldVolume) && !gate.admits(newVolume));
  gate.invalidate();
  gate.acceptProbe(Probe::LegacyCandidate);
  const uint8_t shortOldId[] = {1,1,0x15,9};
  CHECK(gate.acceptLegacyPlatform(shortOldId,4));
  CHECK(gate.admits(oldVolume));
  gate.invalidate();
  CHECK(!gate.admits(oldVolume) && !gate.admits(oldPlatform));
  gate.acceptProbe(Probe::Paged);
  CHECK(gate.admits({true,0x20,0,0x0100,7}) && !gate.admits(newVolume));
  CHECK(!gate.admits({true,0x53,0,0x0500,4}));
  CHECK(gate.acceptPagedProfile(profile));
  CHECK(!gate.admits(newVolume) && !gate.admits(oldVolume));
  gate.invalidate();
  gate.acceptProbe(Probe::Unsupported);
  CHECK(!gate.admits(oldVolume) && !gate.admits(newVolume));

  // Byte-exact fixtures from the DSPi migration guide. This is the same
  // encoder the sketch calls, not a second test-only CRC implementation.
  SerialRequestFrame frame = encodeSerialRequest(probeRequest, nullptr);
  const uint8_t probeHeader[] = {0xa5,2,0x10,0,0,0,1,16,0};
  CHECK(!memcmp(frame.header,probeHeader,9) && frame.crc[0] == 0xa0 && frame.crc[1] == 0xbd);
  frame = encodeSerialRequest(oldPlatform, nullptr);
  const uint8_t legacyHeader[] = {0xa5,2,0x7f,0,0,2,0,7,0};
  CHECK(!memcmp(frame.header,legacyHeader,9) && frame.crc[0] == 0xef && frame.crc[1] == 0xc4);
  const uint8_t minusTwenty[] = {0,0,0xa0,0xc1};
  frame = encodeSerialRequest(newVolume, minusTwenty);
  const uint8_t volumeHeader[] = {0xa5,1,0x60,0,0,0,5,4,0};
  CHECK(!memcmp(frame.header,volumeHeader,9) && frame.crc[0] == 0x36 && frame.crc[1] == 0xc2);

  // Walk the production handshake with scripted replies. No writer is
  // available here: every step must be an exact, bounded discovery read.
  unsigned step=0;
  profile.channels.writable=false;
  gate.invalidate();
  auto paged = [&](const WireRequest &r, DiscoveryReply &reply) {
    static const uint16_t ids[] = {0x0110,0x0120,0x0240};
    if(step>=3) return false;
    CHECK(r.get && r.address==0 && ((r.index&0xff00)|r.opcode)==ids[step]);
    const uint8_t info[] = {'D','S','P','i',1,0,13,0,64,0,0,1,0,0,0,0};
    const uint8_t *bytes = step==0?info:step==1?platform:counts;
    const unsigned size = step==1?7:16;
    CHECK(r.length==size);
    reply.length=size;memcpy(reply.data,bytes,size);++step;return true;
  };
  Profile readProfile{};
  CHECK(discover(gate,paged,&readProfile)==DiscoveryResult::PagedV38 && step==3);
  CHECK(!gate.admits(newVolume) && !gate.admits(oldVolume));
  CoreReadSweep sweep{};
  CoreStatus snapshot{};
  const uint8_t serial[] = "AC600BA9E6A6ED66";
  uint8_t sys[16]{}; sys[4]=0x80; sys[5]=0xbb;
  const uint8_t source[] = {7}, mute[] = {1}, master[] = {0,0,0,0xc3};
  uint8_t meters[39]{};
  meters[0]=0x34; meters[1]=0x12; meters[30]=0x78; meters[31]=0x56;
  meters[32]=12; meters[33]=24; meters[35]=0x80; meters[38]=2;
  const uint8_t name[32] = "Phone Audio";
  const uint8_t preset[] = {3};
  const uint8_t *payloads[] = {serial,sys,source,master,minusTwenty,mute,preset,name,meters};
  const uint16_t coreIds[] = {0x0121,0x0140,0x0310,0x0550,0x0560,0x0561,0x0214,0x0312,0x0910};
  const uint16_t sizes[] = {16,16,1,4,4,1,1,32,39};
  for(unsigned i=0;i<9;++i) {
    const auto r=sweep.request(readProfile);
    CHECK(r.get && r.address==(i==7?7:0) && (r.index|r.opcode)==coreIds[i] && r.length==sizes[i]);
    CHECK(gate.admits(r));
    CHECK(!gate.admits({false,r.opcode,0,r.index,r.length}));
    CHECK(!gate.admits({true,r.opcode,8,r.index,r.length}));
    CHECK(!sweep.accept(readProfile,payloads[i],sizes[i]-1,snapshot));
    CHECK(sweep.accept(readProfile,payloads[i],sizes[i],snapshot));
    CHECK(snapshot.valid==(i==8));
  }
  CHECK(snapshot.activePreset==3 && !strcmp(snapshot.sourceName,"Phone Audio"));
  const uint8_t spdifConfig[] = {4,1,3,5,6,7,8};
  CHECK(coreSpdifSourceMask(spdifConfig,7)==(2|16|32));
  CHECK(coreNextSource(7,1,0x81)==0 && coreNextSource(0,-1,0x81)==7);
  CHECK(coreMediaPinMatches(spdifConfig,7,5) && !coreMediaPinMatches(spdifConfig,7,6));
  uint8_t locked[16]={2,1,0,0,0x80,0xbb};
  CHECK(coreMediaLocked(locked,16,48000) && !coreMediaLocked(locked,16,44100) &&
        !coreMediaLocked(locked,15,48000));
  locked[1]=4;
  CHECK(!coreMediaLocked(locked,16,48000));
  CHECK(coreRestoreMediaSource("ABCD","ABCD",1,true));
  CHECK(!coreRestoreMediaSource("ABCD","DEAD",1,true));
  CHECK(!coreRestoreMediaSource("ABCD","ABCD",7,true));
  CHECK(!coreRestoreMediaSource("ABCD","ABCD",1,false));
  CHECK(coreRestoreMediaSource("ABCD","ABCD",0,true,0));
  CHECK(!coreRestoreMediaSource("ABCD","ABCD",7,true,0));
  uint8_t param[13]={2,2,0,82,0x1f,0x17,1,0,8,0,0,0,1};
  CHECK(pagedNoticeAction(param,13)==PagedNotice::Refresh);
  CHECK(pagedNoticeAction(param,12)==PagedNotice::Ignore);
  param[4]=0x20;
  CHECK(pagedNoticeAction(param,13)==PagedNotice::Ignore);
  uint8_t nameEvent[40]={2,0x0f,0,83,7,8};
  CHECK(pagedNoticeAction(nameEvent,40)==PagedNotice::Refresh);
  nameEvent[4]=8;
  CHECK(pagedNoticeAction(nameEvent,40)==PagedNotice::Ignore);
  const uint8_t bulk[8]={2,3,0,84,8,0,0,0};
  CHECK(pagedNoticeAction(bulk,8)==PagedNotice::Reload);
  CHECK(pagedNoticeAction(bulk,7)==PagedNotice::Ignore);
  CHECK(pagedWriteFeedback(0x0550)==FeedbackMaster && pagedWriteFeedback(0x0560)==FeedbackUser &&
        pagedWriteFeedback(0x0561)==FeedbackMute && pagedWriteFeedback(0x0050)==0 &&
        pagedWriteFeedback(0x0961)==0 && pagedWriteFeedback(0x0211)==(FeedbackReload|FeedbackPreset));
  CHECK(pagedReplyFeedback(0x0550,true,true,0,12,12)==FeedbackMaster);
  CHECK(pagedReplyFeedback(0x0561,true,true,0,11,12)==0);
  CHECK(pagedReplyFeedback(0x0560,true,true,1,12,12)==0);
  CHECK(pagedReplyFeedback(0x0561,false,true,0,12,12)==0);
  CHECK(pagedReplyFeedback(0x0561,true,false,0,12,12)==FeedbackMute);
  PresetDirectorySweep presets{};
  PresetDirectory snapshotDir{};
  const uint8_t dir[]={0x05,0,0,0,2,0,1};
  uint8_t hall[32]="Hall";
  CHECK(presets.request().opcode==0x15 && gate.admits(presets.request()));
  CHECK(!presets.accept(dir,6,snapshotDir) && !snapshotDir.valid);
  CHECK(presets.accept(dir,7,snapshotDir) && !snapshotDir.valid);
  CHECK(presets.request().opcode==0x13 && presets.request().address==0 && gate.admits(presets.request()));
  CHECK(presets.accept(hall,32,snapshotDir));
  CHECK(presets.request().address==2);
  CHECK(presets.accept(hall,32,snapshotDir) && !snapshotDir.valid);
  const uint8_t changed[]={0x01,0,0,0,0,0,1};
  CHECK(!presets.accept(changed,7,snapshotDir) && !snapshotDir.valid);
  CHECK(presets.accept(dir,7,snapshotDir));
  CHECK(presets.accept(hall,32,snapshotDir) && presets.accept(hall,32,snapshotDir));
  CHECK(presets.accept(dir,7,snapshotDir) && snapshotDir.valid && snapshotDir.active==2 &&
        snapshotDir.occupied(0) && !snapshotDir.occupied(1) && snapshotDir.occupied(2) &&
        !strcmp(snapshotDir.names[2],"Hall"));
  const uint8_t userNotice[16]={2,2,0,1,0x64,0x11,4,0,8};
  const uint8_t muteNotice[13]={2,2,0,2,0x68,0x11,1,0,8,0,0,0,1};
  CHECK(pagedNoticeFeedback(userNotice,sizeof(userNotice))==FeedbackUser);
  CHECK(pagedNoticeFeedback(muteNotice,sizeof(muteNotice))==FeedbackMute);
  CHECK(pagedNoticeFeedback(muteNotice,12)==0);
  const uint8_t sourceNotice[]={2,2,0,0,0x44,0x11,1,0,0,0,0,0,1};
  CHECK(pagedNoticeFeedback(sourceNotice,sizeof(sourceNotice))==FeedbackSource);
  PagedFeedbackQueue changes{};
  changes.add(FeedbackMute,10,100);changes.add(FeedbackUser,11,105);
  CHECK(changes.next(10,106)==0 && changes.next(11,106)==FeedbackUser);
  changes.clear(FeedbackUser);
  CHECK(changes.next(11,106)==0);
  changes.add(FeedbackMaster,11,110);
  const uint32_t before=changes.revision();
  changes.add(FeedbackMaster,11,111);
  changes.confirm(FeedbackMaster,before);
  CHECK(changes.next(11,112)==FeedbackMaster);
  CHECK(changes.next(11,2000)==0);
  CoreReadSweep inProgress{};
  CoreStatus live{};
  for(unsigned i=0;i<5;++i) CHECK(inProgress.accept(readProfile,payloads[i],sizes[i],live));
  const uint8_t updated[] = {0,0,0xc0,0xc1}; // -24 dB
  CHECK(inProgress.mergeVerifiedLevel(FeedbackUser,updated,4,live) && live.userDb==-24);
  CHECK(!inProgress.mergeVerifiedLevel(FeedbackUser,updated,3,live));
  for(unsigned i=5;i<9;++i) CHECK(inProgress.accept(readProfile,payloads[i],sizes[i],live));
  CHECK(live.valid && live.userDb==-24);
  // A load that was accepted but never selected the requested slot must not
  // restore listening gain or unmute, nor send the load a second time.
  std::vector<int> actions;
  auto runPreset = [&](uint8_t observed, bool perPreset=false, float presetDb=-36) {
    return guardedPresetLoad(2,-24,false,perPreset,
      [&](float db){actions.push_back(int(db));return true;},
      [&](bool mute){actions.push_back(mute?101:100);return true;},
      [&](uint8_t slot){actions.push_back(200+slot);return true;},
      [&](uint8_t slot){return slot==observed;},
      [&](float &db){db=presetDb;return true;},
      [&](){actions.push_back(300);return true;});
  };
  CHECK(!runPreset(1));
  CHECK((actions==std::vector<int>{-60,101,202}));
  actions.clear();
  CHECK(runPreset(2));
  CHECK((actions==std::vector<int>{-60,101,202,-60,101,300,-24,100}));
  actions.clear();
  CHECK(runPreset(2,true));
  CHECK((actions==std::vector<int>{-60,101,202,101,-60,300,-36,100}));
  actions.clear();
  CHECK(!runPreset(2,true,NAN));
  CHECK((actions==std::vector<int>{-60,101,202,101}));
  ClipHold clips;
  clips.observe(1u,100);
  CHECK(clips.active(399)==1u);
  clips.observe(3u,1500);
  CHECK(clips.active(2200)==2u);
  CHECK(clips.active(3500)==0u);
  clips.observe(0u,3550);
  clips.observe(1u,3600);
  CHECK(clips.active(3601)==1u);
  const uint8_t newName[32]="Evening";
  CHECK(pagedPresetWriteAllowed({false,0x13,2,0x0200,8},newName));
  CHECK(!pagedPresetWriteAllowed({false,0x13,10,0x0200,8},newName));
  CHECK(!pagedPresetWriteAllowed({false,0x13,2,0x0300,8},newName));
  CHECK(!pagedPresetWriteAllowed({false,0x13,2,0x0200,7},newName));
  CHECK(pagedPresetWriteAllowed({false,0x10,2,0x0200,0},nullptr));
  CHECK(!pagedPresetWriteAllowed({false,0x12,2,0x0200,0},nullptr));
  const uint8_t clearInput[]={0};
  CHECK(pagedSourceNameWriteAllowed({false,0x12,6,0x0300,8},newName));
  CHECK(pagedSourceNameWriteAllowed({false,0x12,1,0x0300,1},clearInput));
  CHECK(!pagedSourceNameWriteAllowed({false,0x12,8,0x0300,8},newName));
  CHECK(!pagedSourceNameWriteAllowed({false,0x12,1,0x0300,7},newName));
  CHECK(!pagedSourceNameWriteAllowed({false,0x13,1,0x0300,8},newName));
  CHECK(pagedPresetSaveEvidence(2,3,0,2,4)==PresetSaveEvidence::Observed);
  CHECK(pagedPresetSaveEvidence(2,2,4,2,4)==PresetSaveEvidence::Accepted);
  CHECK(pagedPresetSaveEvidence(2,3,0,3,4)==PresetSaveEvidence::Unconfirmed);
  CHECK(snapshot.source==7 && snapshot.userMute && snapshot.masterDb==-128 &&
        snapshot.userDb==-20 && snapshot.rate==48000 && !strcmp(snapshot.serial,(const char*)serial));
  CHECK(snapshot.peaks[0]==0x1234 && snapshot.peaks[15]==0x5678 &&
        snapshot.clipFlags==0x8000 && snapshot.activeInputs==2);
  CHECK(coreOutputPair(readProfile,snapshot).left == snapshot.peaks[8]);
  CoreWrite control{};
  CHECK(makeCoreVolumeWrite(true,-128,control) && coreWriteAllowed(readProfile,control));
  CHECK(control.request.index==0x0500 && control.request.opcode==0x50 && !control.request.get);
  CHECK(coreWriteMatches(control,master,4) && !coreWriteMatches(control,minusTwenty,4));
  CHECK(!makeCoreVolumeWrite(false,-128,control) && !makeCoreVolumeWrite(true,1,control));
  CHECK(makeCoreVolumeWrite(false,-20,control) && coreWriteMatches(control,minusTwenty,4));
  CHECK(!coreWriteMatches(control,minusTwenty,3));
  CHECK(coreWriteAllowed(readProfile,coreByteWrite(0x0310,7)));
  CHECK(!coreWriteAllowed(readProfile,coreByteWrite(0x0310,8)));
  CHECK(!coreWriteAllowed(readProfile,coreByteWrite(0x0561,2)));
  CHECK(!coreWriteAllowed(readProfile,coreByteWrite(0x0214,1)));
  CHECK(!coreWriteAllowed({},coreByteWrite(0x0561,0)));
  unsigned writes=0, reads=0;
  auto set = [&](const CoreWrite&) {++writes; return true;};
  auto read = [&](const WireRequest &r, uint8_t *out) {
    CHECK(r.get && r.index==0x0500 && r.opcode==0x60 && r.length==4);
    memcpy(out,++reads==1?master:minusTwenty,4); return true;
  };
  CHECK(verifyCoreWrite(readProfile,control,2,set,read) && writes==1 && reads==2);
  reads=0;
  CHECK(!verifyCoreWrite(readProfile,control,1,set,read) && writes==2 && reads==1);
  CHECK(!gate.admits({true,0x10,0,0x0900,19}));
  CHECK(!gate.admits({true,0x40,0,0x0200,16}));
  CHECK(!sweep.accept(readProfile,sys,16,snapshot)); // Stale status cannot pass as serial.
  step=0;
  auto legacy = [&](const WireRequest &r, DiscoveryReply &reply) {
    CHECK(r.get && r.address==0);
    if(step++==0){ CHECK(r.index==0x0100 && r.opcode==0x10); reply.status=2; }
    else { CHECK(r.index==2 && r.opcode==0x7f && r.length==7); reply.length=7;memcpy(reply.data,oldId,7); }
    return true;
  };
  CHECK(discover(gate,legacy)==DiscoveryResult::Legacy && step==2 && gate.admits(oldVolume));
  step=0;
  auto noReply = [&](const WireRequest &r, DiscoveryReply &) {
    CHECK(r.get && r.index==0x0100 && r.opcode==0x10); ++step; return false;
  };
  CHECK(discover(gate,noReply)==DiscoveryResult::NotReady && step==1);
  CHECK(!gate.admits(oldVolume) && !gate.admits(newVolume));
  std::printf("DSPi protocol/profile: %u checks, %u failures\n",checks,failures);
  return failures ? 1 : 0;
}
