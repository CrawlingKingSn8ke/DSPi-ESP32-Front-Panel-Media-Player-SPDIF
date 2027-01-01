"""Run the real sketch's direct discovery against a scripted serial peer."""
import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--zig", type=Path, required=True)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
firmware = root / "firmware" / "DSPi_ESP32_Front_Panel_v1_1_2"
sketch = (firmware / (firmware.name + ".ino")).read_text(encoding="utf-8")
network_panel = (firmware / "NetworkPlayerPanel.inc").read_text(encoding="utf-8")
network_source = next(line for line in network_panel.splitlines()
                      if line.strip().startswith("static bool sourceMatches()"))
meter_start = sketch.index("void drawLevelBars()\n{")
meter_end = sketch.index("\n}", meter_start) + 2
input_pair_start = sketch.index("static DspiProtocol::CoreOutputPair analogVuInputPair()\n{")
input_pair_end = sketch.index("\n}", input_pair_start) + 2
list_start = sketch.index("bool isSystemSettingsListPage(MenuPage page)\n{")
list_end = sketch.index("\n}", list_start) + 2
start = sketch.index("static DspiProtocol::CommandGate directProtocol;")
end = sketch.index("void dspiRecoverAfterTimeout(uint8_t request)\n{", start)
route_start = sketch.index("struct MediaDspiRouteSnapshot {")
route_end = sketch.index("bool mediaPresetRefreshPending", route_start)
restore_start = sketch.index("bool restoreDspiMediaRoute()\n{")
restore_end = sketch.index("void serviceMediaRouteRestore()", restore_start)
activate_start = sketch.index("static bool activatePagedMediaRoute(uint32_t rate)\n{")
activate_end = sketch.index("bool activateDspiMediaRoute(", activate_start)
preset_start = sketch.index("static const char *editDirectPagedPreset(")
preset_end = sketch.index("bool loadPreset(", preset_start)
spectrum_start = sketch.index("static bool pagedSpectrumExchange(")
spectrum_end = sketch.index("static bool spectrumGet(", spectrum_start)
effects_start = sketch.index("static DspiTxnResult exchangePagedEffect(")
effects_end = sketch.index("DspiTxnResult dspiGetResult(", effects_start)
meta_start = sketch.index("String audioMetaText()\n{")
meta_end = sketch.index("\n}", meta_start) + 2
code = r"""
#include "DspiProtocolProfile.h"
#include "PanelControlMenus.h"
#include "DspiPanelPagedAudio.h"
#include "SourceNames.h"
#include "DspiLinkTransport.h"
#include "DspiLinkSpectrum.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using std::max;
using DspiProtocol::WireRequest;
static uint32_t now=100;
uint32_t millis(){return now++;}
void delay(unsigned ms){now+=ms;}
constexpr unsigned DSPI_RESPONSE_TIMEOUT_MS=160;
constexpr uint8_t UART_RESP_SET=0x81, UART_RESP_GET=0x82, UART_TYPE_NOTIFY=0x40;
constexpr uint8_t CTRL_STATUS_BUSY=1;
constexpr uint8_t REQ_RTA_GET_CAPS=0x0A,REQ_RTA_GET_CONFIG=0x09,REQ_RTA_SET_CONFIG=0x08,REQ_RTA_GET_BANDS=0x0B;
enum ReadResult {DSPI_FRAME_OK, DSPI_FRAME_TIMEOUT};
enum DspiTxnResult {DSPI_TXN_OK,DSPI_TXN_BUSY,DSPI_TXN_ERROR,DSPI_TXN_TIMEOUT};
enum {VIEW_MENU=1,PAGE_PICO_WIFI=12,PAGE_PICO_BLUETOOTH=13,VIEW_HOME=14,VIEW_BT_NOW_PLAYING=18,
      VIEW_VISUALIZER=15,VIEW_CHANGE_OVERLAY=16,CHANGE_OVERLAY_PRESET=17};
enum MenuPage {PAGE_PICO_WIRELESS=18,PAGE_FEATURES,PAGE_SYSTEM,PAGE_LOUDNESS,PAGE_CROSSFEED,
    PAGE_LEVELLER,PAGE_PSYBASS,PAGE_BLUETOOTH,PAGE_SCREEN_SETTINGS,PAGE_IDLE_SCREEN,
    PAGE_SPECTRUM,PAGE_SPECTRUM_COLOURS,PAGE_THEME,PAGE_VOLUME_DISPLAY};
static uint8_t uiView=0,menuPage=0,menuIndex=0;
static uint8_t changeOverlayKind=0;
static bool bluetoothPhoneVolumeOverlay=false;
static void showMediaVolumeOverlay(){}
struct UartFrame {uint8_t type,status;uint16_t length;uint8_t payload[172];};
static std::vector<WireRequest> requests;
static int device=0;
static bool finalFirmware=false;
static bool finalLimitQueued=false;
static bool finalOtherPending=false, finalHold=false, finalSaveFails=false;
static unsigned finalStoreRequests=0, finalSaveCount=0, finalSaveDue=0;
static uint8_t finalSaveError=0;
static bool notification=true;
static bool busy=false;
static bool applyWrite=true;
static uint8_t muteState=1;
static float masterDb=-20;
static float savedMasterDb=-20;
static uint8_t masterMode=1;
static unsigned masterSaves=0;
static uint8_t activePreset=3;
static unsigned loads=0;
static bool applyPreset=true;
static uint16_t occupiedPresets=4;
static unsigned saves=0,renames=0,panelSaves=0;
static char presetNames[10][32]={{},{},{"Hall"}};
static char sourceNames[8][32]={{},{},{},{},{},{},{},{"BT"}};
static unsigned sourceWrites=0;
static bool applySave=true,applyRename=true;
static uint8_t rtaConfig[12]={3,1,1,0,10,0,120,0,24,1,0,0};
static unsigned rtaWrites=0;
static float outputDelay=2.0f;
static bool radioFitted=true;
static uint8_t wifiEnabled=0,loudness=0;
static unsigned wifiWrites=0;
static uint8_t btTransportCommand=0;
static uint8_t userDbHigh=0xa0;
static uint8_t liveSource=7, rxPin=5;
static uint8_t spdifCodec=0;
static bool shortCodecReply=false;
static bool lostCodecReply=false;
static uint32_t lockRate=48000;
static bool dspiRequestInFlight=false;
enum InputSource : uint8_t { SRC_USB=0, SRC_OPTICAL=1, SRC_ADAT=3, SRC_MAX=6 };
constexpr InputSource MEDIA_DSPI_SPDIF_SOURCE=SRC_OPTICAL;
constexpr uint8_t MEDIA_PICO_SPDIF_RX_PIN=5, REQ_GET_INPUT_SOURCE=0x10;
static struct {bool connected=false; InputSource source=SRC_USB;
  uint8_t spdifState=0,adatState=0; bool spdifNonAudio=false;
  uint16_t peaks[17]{}; uint8_t meterChannelCount=0; uint32_t clipFlags=0;} dspi;
static bool getExactByte(uint8_t,uint8_t&){return false;}
static bool setInputSource(InputSource,bool){return false;}
ROUTE_STATE
static struct {bool active(){return false;}bool seeking(){return false;}} mediaPlayerPoc;
constexpr unsigned PRESET_SAVE_REFRESH_MS=350;
static bool savePresetPanelSettings(uint8_t){++panelSaves;return true;}
static bool mediaPlaybackSuspended=false;
static bool mediaTrackTransitionActive(){return false;}
static bool networkMediaGuardQuiet(){return true;}
static bool applyPresetPanelSettings(uint8_t,bool){return true;}
static int shownPreset=-1,shownSource=-1;
static void showPresetChangeOverlay(uint8_t value){shownPreset=value;}
static void showSourceChangeOverlay(InputSource value){shownSource=value;}
static void queueSourceChangeAfterPreset(InputSource value){shownSource=value;}
static void drawMenu(){}
static void panelPagedControlNotice(const uint8_t*,uint16_t){}
namespace DspiLink {
static bool owns=false,blocked=false;
static TransportStatus linkStatus{};
static uint8_t inboundFeedback=0;
bool transportOwnsUart(){return owns;}
TransportStatus transportStatus(){return linkStatus;}
bool hubAllowsLocal(const dspi_request_t &r){return r.is_get || !blocked;}
uint8_t takeHubPagedFeedback(uint32_t gen){
  if(gen!=linkStatus.generation)return 0;
  const auto v=inboundFeedback;inboundFeedback=0;return v;
}
}
static unsigned rawRequests=0,brokerRequests=0;
static struct {void println(const char*){} template<class...Args> void printf(const char*,Args...){} } Serial;
void dspiSendRequest(bool get,uint8_t op,uint16_t value,uint16_t index,const uint8_t* data,uint16_t length){
  ++rawRequests;
  requests.push_back({get,op,value,index,length});
  if(!get){
    assert(device==1);
    if(op==0x61 && index==0x0500 && length==1 && data) {if(applyWrite)muteState=data[0];}
    else if(op==0x50 && index==0x0500 && length==4 && data) {memcpy(&masterDb,data,4);if(finalFirmware)finalLimitQueued=true;}
    else if(op==0x51 && index==0x0500 && length==1 && data) {assert(muteState==1);masterMode=data[0];}
    else if(finalFirmware&&op==0x22&&index==0x0200&&!value&&!length&&!data) {
      assert(!finalOtherPending&&!finalHold&&finalLimitQueued);
      ++finalStoreRequests;
      finalSaveDue=now+160;
    }
    else if(op==0x52 && index==0x0500 && value==0 && length==0 && !data) {
      assert(muteState==1 && masterMode==0);savedMasterDb=masterDb;++masterSaves;
    }
    else if(op==0x10 && index==0x0300 && length==1 && data) {if(applyWrite)liveSource=data[0];}
    else if(op==0x23&&index==0x0500&&value==0&&length==4&&data)memcpy(&outputDelay,data,4);
    else if(op==0x30&&index==0x0700&&length==1&&data)loudness=data[0];
    else if(op==0x26&&index==0x0d00&&length==1&&data){wifiEnabled=data[0];++wifiWrites;}
    else if(op==0x56&&index==0x0d00&&length==1&&data)btTransportCommand=data[0];
    else if(op==0x13 && index==0x0200 && value<10 && length>=2 && length<=32 && data){
      ++renames;memset(presetNames[value],0,32);memcpy(presetNames[value],data,length);
    } else if(op==0x12 && index==0x0300 && value<8 && length>=1 && length<=32 && data){
      ++sourceWrites;memset(sourceNames[value],0,32);memcpy(sourceNames[value],data,length);
    }
    else assert(false);
  }
}
bool dspiIsRecoveryMarker(const UartFrame&){return false;}
ReadResult dspiReadFrame(UartFrame &frame,uint16_t){
  if(notification){notification=false;frame.type=UART_TYPE_NOTIFY;return DSPI_FRAME_OK;}
  if(device<0)return DSPI_FRAME_TIMEOUT;
  frame.type=UART_RESP_GET;
  const auto &r=requests.back();
  if(!r.get){frame.type=UART_RESP_SET;return DSPI_FRAME_OK;}
  if(lostCodecReply&&r.index==0x0300&&r.opcode==0x28)return DSPI_FRAME_TIMEOUT;
  if(r.index==0x0200&&r.opcode==0x13)assert(r.address<10);
  else if(r.index==0x0300&&r.opcode==0x12)assert(r.address<8);
  else if(r.index==0x0900&&r.opcode==0x23)assert(r.address<8);
  else assert(r.address==0);
  if(busy){busy=false;frame.status=CTRL_STATUS_BUSY;return DSPI_FRAME_OK;}
  auto bytes=[&](const std::vector<uint8_t> &p){frame.length=p.size();memcpy(frame.payload,p.data(),p.size());};
  if(r.index==0x0100&&r.opcode==0x10&&r.length==16){
    if(device==1)bytes({'D','S','P','i',1,0,13,0,64,0,0,1,0,0,0,0});
    else frame.status=2;
  }else if(!device&&r.index==2&&r.opcode==0x7f&&r.length==7)
    bytes({1,1,0x16,9,1,6,0});
  else if(device==1&&r.index==0x0100&&r.opcode==0x20&&r.length==7)
    bytes({1,1,0x17,8,1,7,uint8_t(finalFirmware?0:3)});
  else if(device==1&&r.index==0x0200&&r.opcode==0x40&&r.length==16)
    bytes({uint8_t(finalFirmware?42:38),1,16,8,8,12,uint8_t(finalFirmware?0x3c:0x20),uint8_t(finalFirmware?0x16:0x17),1,0,0x17,0,0,0,0,0});
  else if(device==1&&r.index==0x0100&&r.opcode==0x21)
    bytes({'A','C','6','0','0','B','A','9','E','6','A','6','E','D','6','6'});
  else if(device==1&&r.index==0x0100&&r.opcode==0x40)
    bytes({0,0,0,0,0x80,0xbb,0,0,0,0,0,0,0,0,0,0});
  else if(device==1&&r.index==0x0300&&r.opcode==0x10) bytes({liveSource});
  else if(device==1&&r.index==0x0300&&r.opcode==0x24) bytes({4,1,1,rxPin,6,7,8});
  else if(device==1&&r.index==0x0300&&r.opcode==0x28) {
    assert(r.length==16);
    std::vector<uint8_t> data(shortCodecReply?15:16); data[0]=spdifCodec; bytes(data);
  }
  else if(device==1&&r.index==0x0300&&r.opcode==0x20)
    bytes({2,liveSource,0,0,uint8_t(lockRate),uint8_t(lockRate>>8),0,0,0,0,0,0,0,0,0,0});
  else if(device==1&&r.index==0x0500&&r.opcode==0x50) {
    std::vector<uint8_t> data(4);memcpy(data.data(),&masterDb,4);bytes(data);
  }
  else if(device==1&&r.index==0x0500&&r.opcode==0x60) bytes({0,0,userDbHigh,0xc1});
  else if(device==1&&r.index==0x0500&&r.opcode==0x51) bytes({masterMode});
  else if(device==1&&r.index==0x0500&&r.opcode==0x53) {
    std::vector<uint8_t> data(4);memcpy(data.data(),&savedMasterDb,4);bytes(data);
  }
  else if(device==1&&r.index==0x0500&&r.opcode==0x61) bytes({muteState});
  else if(device==1&&r.index==0x0500&&r.opcode==0x23) {
    std::vector<uint8_t> data(4);memcpy(data.data(),&outputDelay,4);bytes(data);
  }
  else if(device==1&&r.index==0x0200&&r.opcode==0x14) bytes({activePreset});
  else if(device==1&&r.index==0x0200&&r.opcode==0x15) {
    if(finalFirmware)bytes({uint8_t(occupiedPresets),uint8_t(occupiedPresets>>8),0,0,activePreset});
    else bytes({uint8_t(occupiedPresets),uint8_t(occupiedPresets>>8),0,0,activePreset,0,0});
  }
  else if(device==1&&finalFirmware&&r.index==0x0300&&r.opcode==0x13)bytes({0xff,3,0xff,1});
  else if(device==1&&finalFirmware&&r.index==0x0200&&r.opcode==0x21) {
    if(finalSaveDue&&now>=finalSaveDue){
      finalSaveDue=0;
      if(finalSaveFails)finalSaveError=2;
      else {++finalSaveCount;savedMasterDb=masterDb;finalLimitQueued=false;}
    }
    const auto flags=(finalLimitQueued?12:0)|(finalOtherPending?2:0)|
        (finalHold?16:0)|(finalSaveError?32:0);
    bytes({uint8_t(flags),0,finalSaveError,uint8_t(finalLimitQueued?0xff:0),
           uint8_t(finalSaveCount),0,0,0,
           uint8_t((finalLimitQueued?0x40:0)|(finalOtherPending?0x08:0)),0,0,0,0,0,0,0});
  }
  else if(device==1&&r.index==0x0200&&r.opcode==0x13) {
    auto name=std::vector<uint8_t>(32);memcpy(name.data(),presetNames[r.address],32);bytes(name);
  }
  else if(device==1&&r.index==0x0300&&r.opcode==0x12) {auto n=std::vector<uint8_t>(32);memcpy(n.data(),sourceNames[r.address],32);bytes(n);}
  else if(device==1&&r.index==0x0900&&r.opcode==0x10) { auto m=std::vector<uint8_t>(39);m[38]=2;bytes(m); }
  else if(device==1&&r.index==0x0900&&r.opcode==0x20) { bytes(std::vector<uint8_t>(rtaConfig,rtaConfig+12)); }
  else if(device==1&&r.index==0x0900&&r.opcode==0x23) { auto m=std::vector<uint8_t>(82);m[0]=3;m[1]=r.address;m[3]=37;bytes(m); }
  else if(device==1&&r.index==0x0700&&r.opcode==0x30)bytes({loudness});
  else if(device==1&&r.index==0x0d00&&r.opcode==0x14)bytes({uint8_t(!radioFitted),1,0,0,0,0,0,0});
  else if(device==1&&r.index==0x0d00&&r.opcode==0x26)bytes({wifiEnabled});
  else if(device==1&&r.index==0x0d00&&r.opcode==0x20){
    auto v=std::vector<uint8_t>(33);v[0]=5;memcpy(v.data()+1,"Audio",5);bytes(v);
  }
  else if(device==1&&r.index==0x0d00&&r.opcode==0x57){
    assert(r.length==172);
    auto v=std::vector<uint8_t>(172);v[0]=0x61;v[1]=1;memcpy(v.data()+4,"Walk of Life",12);
    v[171]=1;bytes(v);
  }
  else assert(false);
  return DSPI_FRAME_OK;
}
namespace DspiLink {
LinkAdmission executePagedLocal(const dspi_request_t &r,uint32_t gen,uint8_t *out,uint16_t cap,dspi_reply_t &reply){
  if(!owns || !linkStatus.pagedIdentityKnown || gen!=linkStatus.generation)return LinkAdmission::Offline;
  ++brokerRequests;
  requests.push_back({r.is_get,r.request,r.value,r.index,r.length});
  if (!r.is_get) {
    if(r.index==0x0500&&r.request==0x61&&r.length==1) muteState=r.payload[0];
    else if(r.index==0x0d00&&r.request==0x56&&r.length==1)btTransportCommand=r.payload[0];
    else if(r.index==0x0500&&r.request==0x50&&r.length==4) {
      memcpy(&masterDb,r.payload,4);if(finalFirmware)finalLimitQueued=true;
    }
    else if(r.index==0x0500&&r.request==0x51&&r.length==1) {assert(muteState==1);masterMode=r.payload[0];}
    else if(r.index==0x0500&&r.request==0x52&&r.length==0) {assert(muteState==1&&!masterMode);savedMasterDb=masterDb;++masterSaves;}
    else if(r.index==0x0200&&r.request==0x11&&r.length==0) {
      assert(masterDb<=-60 && muteState==1);
      ++loads;
      if(applyPreset)activePreset=r.value;
    } else if(r.index==0x0200&&r.request==0x10&&r.length==0){
      ++saves;
      if(applySave){activePreset=r.value;occupiedPresets|=1u<<r.value;}
    } else if(r.index==0x0200&&r.request==0x13&&r.length>=2&&r.length<=32){
      ++renames;
      if(applyRename){memset(presetNames[r.value],0,32);memcpy(presetNames[r.value],r.payload,r.length);}
    } else if(r.index==0x0300&&r.request==0x12&&r.value<8&&r.length>=1&&r.length<=32){
      ++sourceWrites;memset(sourceNames[r.value],0,32);memcpy(sourceNames[r.value],r.payload,r.length);
    } else if(r.index==0x0900&&r.request==0x20&&r.value==0&&r.length==12){
      ++rtaWrites;memcpy(rtaConfig,r.payload,12);
    } else assert(false);
  }
  UartFrame frame{};
  if(dspiReadFrame(frame,160)!=DSPI_FRAME_OK) return LinkAdmission::Offline;
  assert(frame.length<=cap);
  if(frame.length)memcpy(out,frame.payload,frame.length);
  reply={DSPI_REPLY_ANSWERED,frame.status,out,frame.length,1};
  return LinkAdmission::Accepted;
}
}
SKETCH_DISCOVERY
NETWORK_SOURCE
SKETCH_MEDIA
static bool networkOwnsPage(int){return false;}
static bool linkOwnsPage(int){return false;}
static bool panelOwnsPage(int){return false;}
static bool isSubSynthPage(int){return false;}
static bool isTubeLimiterPage(int){return false;}
LIST_POLICY
static bool homeMeterInput=false,analogPeakSampleValid=true,volumeMuted=false,over=false;
static uint8_t meterLeftChannelIndex(){return dspi.meterChannelCount>=17?8:2;}
INPUT_METER_PAIR
using String=std::string;
static bool isSpdifSource(InputSource s){return s==1||(s>=4&&s<=6);}
static String sampleRateTextFor(uint32_t hz){return hz==48000?"48.0kHz":"";}
static String sampleRateText(){return "48.0kHz";}
AUDIO_META_LABEL
static struct {
  void setTextSize(int){} void setTextColor(int){} void setCursor(int,int){}
  void print(const char* s){if(!strcmp(s,"OVR"))over=true;}
} canvasObject,*canvas=&canvasObject;
static int uiMainText(){return 0;} static int uiClip(){return 0;}
static bool displayedVolumeMuted(){return volumeMuted;}
static bool outputClipActive(){return false;}
static float peakToMeterWidth(unsigned peak,float width){return peak?width:0;}
static float meterLeftActive=163,meterRightActive=151,meterLeftTrail=192,meterRightTrail=175;
static std::vector<int> paintedWidths;
static void drawGradientBar(int,int,int active,int,int,int){paintedWidths.push_back(active);}
DRAW_METERS
int main(){
  const WireRequest legacyVolume{false,0xda,0,2,4};
  const uint8_t bulkNotice[]={2,3,0,1,8,0,0,0};
  assert(handlePagedOrUnidentifiedNotification(bulkNotice,8));
  assert(dspiIdentifyDirect() && requests.size()==2 && directProtocol.admits(legacyVolume));
  assert(!handlePagedOrUnidentifiedNotification(bulkNotice,8));
  assert(dspiIdentifyDirect() && requests.size()==2);
  device=1;dspiInvalidateDirectIdentity();
  assert(!dspiIdentifyDirect() && requests.size()==5 && !directProtocol.admits(legacyVolume));
  assert(!dspiIdentifyDirect() && requests.size()==5);
  DspiLink::owns=true; serviceDirectPagedStatus(); DspiLink::owns=false;
  dspiRequestInFlight=true; serviceDirectPagedStatus(); dspiRequestInFlight=false;
  assert(requests.size()==5);
  for(unsigned n=0;n<9;++n){now+=150;serviceDirectPagedStatus();}
  assert(requests.size()==14 && directPagedStatus.valid && directPagedStatus.source==7 &&
         directPagedStatus.rate==48000 && directPagedStatus.userMute &&
         directPagedStatus.activePreset==3 && !strcmp(directPagedStatus.sourceName,"BT"));
  assert(handlePagedOrUnidentifiedNotification(bulkNotice,8) && directPagedReload);
  serviceDirectPagedStatus();
  assert(requests.size()==14 && !directPagedReload);
  busy=true;now+=150;serviceDirectPagedStatus();
  assert(requests.size()==15 && directPagedStatus.valid &&
         directPagedProfile.layout==DspiProtocol::Layout::V38);
  device=-1;now+=1500;serviceDirectPagedStatus();
  assert(requests.size()==16 && !directPagedStatus.valid);
  device=-1;dspiInvalidateDirectIdentity();
  assert(!dspiIdentifyDirect() && requests.size()==17 && !directProtocol.admits(legacyVolume));
  device=0;now+=1200;
  assert(dspiIdentifyDirect()&&requests.size()==19 && directProtocol.admits(legacyVolume));
  const auto off=DspiProtocol::coreByteWrite(0x0561,0);
  assert(!runDirectCoreWrite(off,2) && requests.size()==19);
  device=1;dspiInvalidateDirectIdentity();dspiIdentifyDirect();
  for(unsigned n=0;n<9;++n){now+=150;serviceDirectPagedStatus();}
  assert(runDirectCoreWrite(off,2) && muteState==0 && !directPagedStatus.userMute &&
         requests.size()==33);
  applyWrite=false;
  assert(!runDirectCoreWrite(DspiProtocol::coreByteWrite(0x0561,1),2) &&
         !directPagedStatus.userMute && requests.size()==36);
  DspiLink::owns=true;
  assert(!runDirectCoreWrite(off,2) && requests.size()==36);
  DspiLink::owns=false;applyWrite=true;
  assert(toggleDirectUserMute() && muteState==1);
  assert(toggleDirectUserMute() && muteState==0);
  auto capture=[] {
    mediaRoute={};mediaRoute.captured=true;mediaRoute.paged=true;mediaRoute.source=(InputSource)liveSource;
    memcpy(mediaRoute.pagedSerial,directPagedStatus.serial,17);
  };
  capture();rxPin=6;
  assert(!activatePagedMediaRoute(48000) && liveSource==7);
  rxPin=5;lockRate=44100;
  assert(!activatePagedMediaRoute(48000) && liveSource==1);
  assert(restoreDspiMediaRoute() && liveSource==7);
  capture();lockRate=48000;
  assert(activatePagedMediaRoute(48000) && liveSource==1);
  assert(sourceMatches()); // Paged S/PDIF1 playback must not depend on legacy UART state.
  directPagedStatus.source=0;
  assert(!sourceMatches()); // A confirmed external change still releases the route.
  directPagedStatus.source=1;
  liveSource=0; // Console took over before the next poll/resume.
  assert(!activatePagedMediaRoute(48000) && liveSource==0);
  assert(restoreDspiMediaRoute() && liveSource==0);
  assert(!strcmp(editDirectPagedPreset(2,false,false,"Direct",false),"Name updated") && renames==1);
  strcpy(presetNames[2],"Hall");renames=0;
  PanelControlMenus::Frame delayFrame;
  delayFrame.get=false;delayFrame.request=0x78;delayFrame.length=4;
  PanelControls::putFloatLE(delayFrame.bytes,3.25f);
  assert(exchangeDirectPanelAudio(delayFrame).status==PanelControlMenus::WireStatus::Ok);
  delayFrame.get=true;delayFrame.request=0x79;
  auto delayReply=exchangeDirectPanelAudio(delayFrame);
  assert(delayReply.status==PanelControlMenus::WireStatus::Ok&&PanelControlMenus::wireFloat(delayReply.bytes)==3.25f);
  WireRequest loudWrite{};
  assert(pagedEffectRequest(false,0x58,0,1,loudWrite));
  const uint8_t on[]={1};
  assert(exchangePagedEffect(loudWrite,on,nullptr,0)==DSPI_TXN_OK);
  auto loudRead=loudWrite;loudRead.get=true;uint8_t observed[1]{};
  assert(exchangePagedEffect(loudRead,nullptr,observed,1)==DSPI_TXN_OK&&observed[0]==1);
  radioFitted=false;probePicoWireless();assert(!picoWirelessCurrent());
  radioFitted=true;probePicoWireless();assert(picoWirelessCurrent());
  uiView=VIEW_MENU;menuPage=PAGE_PICO_WIFI;
  assert(servicePicoWireless()&&picoWireless.enabledKnown&&!picoWireless.enabled);
  assert(!strcmp(requestPicoWifiToggle(),"Press again to turn on")&&wifiWrites==0);
  wifiEnabled=1;
  assert(!strcmp(requestPicoWifiToggle(),"Setting changed - try again")&&wifiWrites==0);
  wifiEnabled=0;
  assert(!strcmp(requestPicoWifiToggle(),"Press again to turn on"));
  assert(!strcmp(requestPicoWifiToggle(),"Pico Wi-Fi change requested")&&wifiWrites==1);
  assert(servicePicoWireless()&&picoWireless.enabledKnown&&picoWireless.enabled);
  uiView=0;
  uint8_t bt[172]{}, next=4;
  assert(picoRadioExchange(true,0x57,bt,sizeof(bt)) && bt[171]==1);
  assert(picoRadioExchange(false,0x56,&next,1) && btTransportCommand==4);
  SourceNames editor;
  constexpr uint8_t opticalOnly=2;
  assert(editor.service(now,true,exchangeDirectSourceName,nullptr,opticalOnly,350)&&editor.known(1));
  assert(editor.begin(1,"TV",""));
  assert(editor.service(now+=100,true,exchangeDirectSourceName,nullptr,opticalOnly,350));
  assert(!editor.service(now+=100,false,exchangeDirectSourceName,nullptr,opticalOnly,350)&&sourceWrites==0);
  assert(editor.service(now,true,exchangeDirectSourceName,nullptr,opticalOnly,350)&&sourceWrites==1);
  assert(editor.service(now+=350,true,exchangeDirectSourceName,nullptr,opticalOnly,350));
  assert(editor.takeResult()==SourceNames::Result::Confirmed&&!strcmp(editor.name(1),"TV"));
  assert(editor.begin(1,"","TV"));
  strcpy(sourceNames[1],"Console");
  assert(editor.service(now+=100,true,exchangeDirectSourceName,nullptr,opticalOnly,350)&&sourceWrites==1);
  assert(editor.takeResult()==SourceNames::Result::Changed&&!strcmp(editor.name(1),"Console"));
  DspiLink::owns=true;
  auto &worker=DspiLink::linkStatus;
  worker.pagedIdentityKnown=true;worker.generation=5;
  worker.pagedIdentity.platform[0]=1;worker.pagedIdentity.platform[3]=8;
  memcpy(worker.pagedIdentity.serial,"AC600BA9E6A6ED66",17);
  const unsigned rawBefore=rawRequests;
  for(unsigned i=0;i<9;++i){now+=150;serviceDirectPagedStatus();}
  assert(directCoreUsable() && directPagedStatus.source==0 && brokerRequests==9 &&
         rawRequests==rawBefore);
  assert(toggleDirectUserMute() && muteState==1 && rawRequests==rawBefore);
  DspiLink::blocked=true;
  assert(!toggleDirectUserMute() && muteState==1);
  ++worker.generation;
  assert(!directCoreUsable() && !toggleDirectUserMute());
  for(unsigned i=0;i<9;++i){now+=150;serviceDirectPagedStatus();}
  assert(directCoreUsable() && directPagedStatus.userMute && rawRequests==rawBefore);
  userDbHigh=0xc0;
  DspiLink::inboundFeedback=DspiProtocol::FeedbackUser;
  assert(directPagedStatus.userDb==-20);
  const unsigned commands=brokerRequests;
  now+=150;serviceDirectPagedStatus();
  assert(brokerRequests==commands+1 && requests.back().index==0x0500 &&
         requests.back().opcode==0x60 && directPagedStatus.userDb==-24);
  uint8_t nativeMute[]={2,2,0,25,0x68,0x11,1,0,8,0,0,0,0};
  assert(handlePagedOrUnidentifiedNotification(nativeMute,sizeof(nativeMute)));
  now+=150;serviceDirectPagedStatus();
  now+=150;serviceDirectPagedStatus();
  assert(directPagedStatus.userMute); // The notice alone cannot unmute.
  muteState=0;
  ++nativeMute[3];
  assert(handlePagedOrUnidentifiedNotification(nativeMute,sizeof(nativeMute)));
  now+=150;serviceDirectPagedStatus();
  now+=150;serviceDirectPagedStatus();
  assert(!directPagedStatus.userMute && rawRequests==rawBefore);
  assert(!serviceDirectPresetDirectory() && !directPresetDirectory.valid);
  now+=150;assert(!serviceDirectPresetDirectory() && !directPresetDirectory.valid);
  now+=150;assert(serviceDirectPresetDirectory() && directPresetDirectory.occupied(2) &&
                  !directPresetDirectory.occupied(0) && !strcmp(directPresetDirectory.names[2],"Hall"));
  assert(rawRequests==rawBefore);
  DspiLink::blocked=false;
  assert(!loadDirectPagedPreset(1,false) && loads==0 && muteState==0 && masterDb==-20);
  // Fixture marks slot 2 occupied; the initial live slot is 3.
  assert(loadDirectPagedPreset(2,false) && loads==1 && activePreset==2 && muteState==0 && masterDb==-20);
  activePreset=3;
  applyPreset=false;
  assert(!loadDirectPagedPreset(2,false) && loads==2 && muteState==1 && masterDb==-60);
  assert(!strcmp(editDirectPagedPreset(2,true,false,nullptr,true),"Active preset changed - reopen") && saves==0);
  activePreset=2;
  assert(!strcmp(editDirectPagedPreset(2,true,false,nullptr,true),"Save accepted") && saves==1 && panelSaves==1);
  assert(!strcmp(editDirectPagedPreset(2,false,false,"Living Room",false),"Name updated") && renames==1 && panelSaves==1);
  assert(!strcmp(editDirectPagedPreset(2,true,true,"Kitchen",false),"Slot changed - reopen") && saves==1);
  applySave=false;
  assert(!strcmp(editDirectPagedPreset(4,true,true,"Kitchen",false),"Save accepted - check slot") && saves==2 && renames==1);
  applySave=true;applyRename=false;
  assert(!strcmp(editDirectPagedPreset(4,true,true,"Kitchen",false),"Preset updated; name unknown") && saves==3 && renames==2);
  applyRename=true;
  assert(!strcmp(editDirectPagedPreset(5,true,true,"Office",false),"Preset and name updated") && saves==4 && renames==3 && panelSaves==3);
  assert(editor.begin(1,"","Console"));
  assert(editor.service(now+=100,true,exchangeDirectSourceName,nullptr,opticalOnly,350));
  DspiLink::blocked=true;
  assert(editor.service(now+=100,true,exchangeDirectSourceName,nullptr,opticalOnly,350)&&sourceWrites==1);
  DspiLink::blocked=false;
  assert(editor.service(now+=100,true,exchangeDirectSourceName,nullptr,opticalOnly,350)&&sourceWrites==2);
  assert(editor.service(now+=350,true,exchangeDirectSourceName,nullptr,opticalOnly,350));
  assert(editor.takeResult()==SourceNames::Result::Confirmed&&!editor.name(1)[0]);
  uint8_t config[12]{},band[82]{};
  assert(pagedSpectrumExchange(true,REQ_RTA_GET_CONFIG,0,config,nullptr,12)&&config[9]==1);
  assert(!pagedSpectrumExchange(false,REQ_RTA_SET_CONFIG,0,nullptr,config,12)&&rtaWrites==0);
  assert(!pagedSpectrumExchange(false,0x0e,0,nullptr,nullptr,0)&&rtaWrites==0);
  config[9]=0;config[2]=3;
  assert(pagedSpectrumExchange(false,REQ_RTA_SET_CONFIG,0,nullptr,config,12)&&rtaWrites==1);
  assert(pagedSpectrumExchange(true,REQ_RTA_GET_BANDS,1,band,nullptr,82)&&band[1]==1);
  assert(rawRequests==rawBefore);
  uiView=VIEW_HOME;
  shownSource=shownPreset=-1;
  DspiLink::inboundFeedback=DspiProtocol::pagedWriteFeedback(0x0310);
  now+=150;serviceDirectPagedStatus();
  assert(shownSource<0); // The SET ACK is not confirmation of a staged switch.
  liveSource=1;
  for(unsigned i=0;i<3&&shownSource<0;++i){now+=80;serviceDirectPagedStatus();}
  assert(shownSource==1 && directPagedStatus.source==1);
  activePreset=4;
  DspiLink::inboundFeedback=DspiProtocol::pagedWriteFeedback(0x0211);
  for(unsigned i=0;i<3&&shownPreset<0;++i){now+=80;serviceDirectPagedStatus();}
  assert(shownPreset==4 && directPagedStatus.activePreset==4);
  memset(bt,0,sizeof(bt));
  assert(picoRadioExchange(true,0x57,bt,sizeof(bt)) && bt[171]==1 && rawRequests==rawBefore);
  next=6;
  assert(picoRadioExchange(false,0x56,&next,1) && btTransportCommand==6 && rawRequests==rawBefore);
  directPagedStatus.peaks[8]=0; // One quiet sample, after a prior loud pulse.
  directPagedStatus.peaks[9]=0;
  drawLevelBars();
  const bool smoothMeters=paintedWidths==std::vector<int>{163,151};
  volumeMuted=true;
  paintedWidths.clear(); drawLevelBars(); assert((paintedWidths==std::vector<int>{0,0})&&!over);
  homeMeterInput=true;directPagedStatus.clipFlags=1;directPagedStatus.activeInputs=2;
  directPagedClip.observe(1,now);
  paintedWidths.clear();drawLevelBars();assert((paintedWidths==std::vector<int>{163,151})&&over);
  masterDb=-13.5f;
  assert(refreshDirectMasterLimit()&&directPagedStatus.masterDb==-13.5f);
  muteState=0;
  DspiLink::blocked=true;
  assert(applyDirectMasterLimit(-29.5f)==DspiProtocol::MasterLimitResult::Unavailable && muteState==0 && masterSaves==0);
  DspiLink::blocked=false;
  assert(applyDirectMasterLimit(-29.5f)==DspiProtocol::MasterLimitResult::Saved);
  assert(masterDb==-29.5f && directPagedStatus.masterDb==-29.5f && savedMasterDb==-29.5f && masterSaves==1 && muteState==0);
  uiView=VIEW_HOME;
  directPagedStatus.source=1;directPagedStatus.rate=48000;
  spdifCodec=2;
  const unsigned linkCodecReads=brokerRequests;
  serviceDirectSpdifFormat();
  assert(audioMetaText()=="DTS 48.0kHz" && brokerRequests==linkCodecReads+1);
  assert(rawRequests==rawBefore); // Read through the Link owner, never around it.
  // With neither Console nor Link owning UART, the real direct command filter
  // must allow the exact zero-payload save, not just the live volume SET.
  DspiLink::owns=false;
  now+=1200;
  serviceDirectPagedStatus();
  dspiIdentifyDirect();
  for(unsigned n=0;n<9;++n){now+=150;serviceDirectPagedStatus();}
  assert(directCoreUsable());
  const auto rawBeforeLimit=rawRequests, brokerBeforeLimit=brokerRequests;
  assert(applyDirectMasterLimit(-34.5f)==DspiProtocol::MasterLimitResult::Saved);
  assert(masterDb==-34.5f && savedMasterDb==-34.5f && masterSaves==2 && !muteState);
  assert(rawRequests>rawBeforeLimit && brokerRequests==brokerBeforeLimit);
  const auto rawAfterLimit=rawRequests;
  UartFrame rejected{};
  const uint8_t invalid=0;
  assert(!dspiReadDirectControl({false,0x52,1,0x0500,0},rejected,nullptr));
  assert(!dspiReadDirectControl({false,0x52,0,0x0500,1},rejected,&invalid));
  assert(!dspiReadDirectControl({false,0x22,0,0x0200,0},rejected,nullptr));
  assert(!dspiReadDirectControl({false,0x53,0,0x0500,0},rejected,nullptr));
  assert(rawRequests==rawAfterLimit && masterSaves==2);
  uiView=VIEW_HOME;
  directPagedStatus.source=1;
  directPagedStatus.rate=48000;
  spdifCodec=1;directPagedUiDirty=false;
  serviceDirectSpdifFormat();
  assert(audioMetaText()=="AC-3 48.0kHz" && directPagedUiDirty);
  const unsigned codecReads=rawRequests;
  serviceDirectSpdifFormat();
  assert(rawRequests==codecReads);
  spdifCodec=2;now+=600;serviceDirectSpdifFormat();
  assert(audioMetaText()=="DTS 48.0kHz");
  shortCodecReply=true;now+=600;serviceDirectSpdifFormat();
  assert(audioMetaText()=="DTS 48.0kHz"); // brief missed read is not a format change
  now+=1700;serviceDirectSpdifFormat();
  assert(audioMetaText()=="PCM 48.0kHz"); // don't keep stale codec forever
  shortCodecReply=false;now+=600;serviceDirectSpdifFormat();
  assert(audioMetaText()=="DTS 48.0kHz");
  lostCodecReply=true;now+=600;serviceDirectSpdifFormat();
  assert(directCoreUsable()&&audioMetaText()=="DTS 48.0kHz" &&
         requests.back().index==0x0100 && requests.back().opcode==0x10);
  lostCodecReply=false;
  assert(runDirectCoreWrite(DspiProtocol::coreByteWrite(0x0310,0),2));
  directPagedStatus.rate=48000;
  const unsigned beforeUsb=rawRequests;
  serviceDirectSpdifFormat();
  assert(audioMetaText()=="PCM 48.0kHz" && rawRequests==beforeUsb);
  assert(runDirectCoreWrite(DspiProtocol::coreByteWrite(0x0310,4),2));
  directPagedStatus.rate=48000;
  assert(audioMetaText()=="PCM 48.0kHz"); // previous S/PDIF port's codec was discarded
  spdifCodec=1;serviceDirectSpdifFormat();
  assert(audioMetaText()=="AC-3 48.0kHz");
  spdifCodec=0;now+=600;serviceDirectSpdifFormat();
  assert(audioMetaText()=="PCM 48.0kHz");
  directPagedStatus.rate=0;
  assert(audioMetaText()=="PCM --");
  const bool wirelessList=isSystemSettingsListPage(PAGE_PICO_WIRELESS)&&
      isSystemSettingsListPage(MenuPage(PAGE_PICO_WIFI))&&isSystemSettingsListPage(MenuPage(PAGE_PICO_BLUETOOTH));
  if(!smoothMeters)puts("FAIL: a single zero-peak sample erased both visible meter bars");
  if(!wirelessList)puts("FAIL: Pico Wireless is not using the standard settings list");
  if(!smoothMeters||!wirelessList)return 1;
  finalFirmware=true;device=1;liveSource=0;dspiInvalidateDirectIdentity();now+=1500;
  dspiIdentifyDirect();
  for(unsigned i=0;i<30&&!directCoreUsable();++i){now+=200;serviceDirectPagedStatus();}
  assert(directCoreUsable() && directPagedProfile.layout==DspiProtocol::Layout::V42);
  uint8_t finalDirectory[5]{};
  assert(readDirectCoreValue(0x0215,5,finalDirectory) && finalDirectory[4]==activePreset);
  assert(!readDirectCoreValue(0x0215,7,finalDirectory));
  refreshDirectInputOptions();
  assert((directInputMask&0x300)==0x100); // AirPlay selectable, VBAN not ready.
  const auto startFinalSave=requests.size();
  assert(applyDirectMasterLimit(-27)==DspiProtocol::MasterLimitResult::Saved);
  assert(!finalLimitQueued&&masterDb==-27&&savedMasterDb==-27&&finalStoreRequests==1);
  masterDb=savedMasterDb; // simulate a restart in Last Used mode
  assert(refreshDirectMasterLimit()&&directPagedStatus.masterDb==-27);
  for(size_t i=startFinalSave;i<requests.size();++i) {
    const auto id=requests[i].index|requests[i].opcode;
    assert(id==0x0221||id==0x0222||id==0x0550); // Neither old SAVE nor startup configuration.
  }
  finalOtherPending=true;
  assert(applyDirectMasterLimit(-30)==DspiProtocol::MasterLimitResult::WaitingForSilence);
  assert(finalStoreRequests==1&&savedMasterDb==-27);
  finalOtherPending=false;finalHold=true;
  assert(applyDirectMasterLimit(-31)==DspiProtocol::MasterLimitResult::WaitingForSilence);
  assert(finalStoreRequests==1&&savedMasterDb==-27);
  finalHold=false;finalSaveFails=true;
  assert(applyDirectMasterLimit(-32)==DspiProtocol::MasterLimitResult::AutosaveFailed);
  assert(finalStoreRequests==2&&savedMasterDb==-27);
  finalSaveFails=false;finalSaveError=0;
  DspiLink::owns=true;
  worker.pagedIdentity.wireLayout=42;
  ++worker.generation;
  for(unsigned i=0;i<30&&!directCoreUsable();++i){now+=200;serviceDirectPagedStatus();}
  assert(directCoreUsable()&&directPagedProfile.layout==DspiProtocol::Layout::V42);
  assert(applyDirectMasterLimit(-33)==DspiProtocol::MasterLimitResult::WaitingForSilence);
  assert(finalStoreRequests==2&&savedMasterDb==-27);
  puts("Direct/shared UART: beta3 and final routing, meters, Volume Limit and codec labels PASS");
}
""".replace("ROUTE_STATE", sketch[route_start:route_end]).replace(
    "SKETCH_DISCOVERY", sketch[start:end]).replace("NETWORK_SOURCE", network_source).replace(
    "LIST_POLICY", sketch[list_start:list_end]).replace("INPUT_METER_PAIR", sketch[input_pair_start:input_pair_end]).replace(
    "DRAW_METERS", sketch[meter_start:meter_end]).replace("AUDIO_META_LABEL", sketch[meta_start:meta_end]).replace(
    "SKETCH_MEDIA", sketch[restore_start:restore_end] + sketch[activate_start:activate_end] +
    sketch[preset_start:preset_end] + sketch[spectrum_start:spectrum_end] + sketch[effects_start:effects_end])

with tempfile.TemporaryDirectory(prefix="dspi-discovery-") as temp:
    executable = Path(temp) / "discovery.exe"
    subprocess.run(
        [str(args.zig.resolve()), "c++", "-std=c++17", "-I", str(firmware),
         "-x", "c++", "-", "-o", str(executable)],
        input=code, text=True, check=True,
    )
    subprocess.run([str(executable)], check=True)
