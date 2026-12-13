#include "BluetoothNowPlaying.h"

namespace BtNowPlayingPanel {
using namespace BluetoothNowPlaying;
static Track track;
static Controls controls;
static uint32_t pollAt=0,paintAt=0,lastReply=0,flashUntil=0,messageUntil=0;
static uint8_t flashSlot=0xff,recordPhase=0;
static const char *message="";
static bool haveReply=false;

static void record(){
  constexpr int x=66,y=116;
  canvas->fillCircle(x,y,45,blend565(C_BLACK,uiAccent(),36));
  for(int r=44;r>=18;r-=5)
    canvas->drawCircle(x,y,r,r==44?uiAccent():uiAccentDark());
  canvas->fillCircle(x,y,15,uiAccentDark());
  canvas->drawCircle(x,y,15,uiAccent());
  static const int8_t dx[]={0,8,11,8,0,-8,-11,-8};
  static const int8_t dy[]={-11,-8,0,8,11,8,0,-8};
  canvas->drawLine(x,y,x+dx[recordPhase],y+dy[recordPhase],uiMainText());
  canvas->fillCircle(x,y,2,C_BLACK);
}

static void buttons(uint32_t now){
  for(uint8_t i=0;i<3;++i){
    const int x=61+99*i,y=218;
    const bool lit=i==flashSlot&&int32_t(now-flashUntil)<0;
    const uint16_t ink=track.ready()?(lit?C_BLACK:uiMainText()):uiDimText();
    if(lit)canvas->fillRoundRect(x-36,y-15,72,30,6,uiMainText());
    else canvas->drawRoundRect(x-36,y-15,72,30,6,
        i==controls.focus?uiMainText():uiAccentDark());
    if(i==1&&track.playing()){
      canvas->fillRect(x-6,y-7,4,14,ink);
      canvas->fillRect(x+2,y-7,4,14,ink);
    }else if(i==0){
      canvas->fillRect(x-9,y-7,2,14,ink);
      canvas->fillTriangle(x-7,y,x+6,y-7,x+6,y+7,ink);
    }else{
      canvas->fillTriangle(x-7,y-7,x-7,y+7,x+6,y,ink);
      if(i==2)canvas->fillRect(x+7,y-7,2,14,ink);
    }
  }
}

static void body(uint32_t now){
  // Leave the existing Wi-Fi glyph's right-edge header area untouched.
  canvas->fillRect(0,60,276,14,C_BLACK);
  canvas->fillRect(0,74,UI_W,UI_H-74,C_BLACK);
  record();
  const String title=track.title[0]?String(track.title):track.ready()?
      String("No track info"):haveReply?String("Waiting for phone"):String("Bluetooth Audio");
  drawWrappedMediaTitle(title,123,70,182,2);
  drawFontText(FontSmall,123,126,ellipsizeFontText(FontSmall,cleanDisplayText(String(track.artist),47),182),uiMainText());
  drawFontText(FontSmall,123,147,ellipsizeFontText(FontSmall,cleanDisplayText(String(track.album),47),182),uiDimText());
  if(int32_t(now-messageUntil)<0&&message[0]){
    drawFontText(FontSmall,22,178,message,uiAccent());
  }else if(track.hasProgress()){
    const uint32_t elapsed=track.elapsed(now);
    canvas->drawFastHLine(23,189,219,uiAccentDark());
    canvas->drawFastHLine(23,189,int(uint64_t(elapsed)*219/track.duration),uiAccent());
    char minutes[8]{},seconds[3]{};
    snprintf(minutes,sizeof(minutes),"%lu",static_cast<unsigned long>(elapsed/60000));
    snprintf(seconds,sizeof(seconds),"%02u",unsigned((elapsed/1000)%60));
    const int x=302-fontTextWidth(FontSmall,seconds);
    drawFontRight(FontSmall,302,176,seconds,uiMainText());
    drawFontRight(FontSmall,x-6,176,minutes,uiMainText());
    // Neither the classic nor retro text path can be relied on for a colon.
    canvas->fillRect(x-4,183,2,2,uiMainText());
    canvas->fillRect(x-4,188,2,2,uiMainText());
  }
  buttons(now);
}

static void paint(){
  if(mediaVolumeOverlayVisible)return;
  body(millis());
  flushCanvasRegionLocked(0,60,276,14);
  flushCanvasRegionLocked(0,74,UI_W,UI_H-74);
}
}

bool bluetoothNowPlayingAvailable(){
  return BluetoothNowPlaying::sourceAvailable(directCoreUsable(),directPagedStatus.source);
}

void drawBluetoothNowPlaying(){
  uiView=VIEW_BT_NOW_PLAYING;
  drawBase();
  drawTopStatus();
  drawTaperLine((UI_W/2)-2,57,210,2,uiAccentDark());
  BtNowPlayingPanel::body(millis());
  flushCanvasLocked();
}

void enterBluetoothNowPlaying(){
  if(!bluetoothNowPlayingAvailable())return;
  using namespace BtNowPlayingPanel;
  track={};controls={};haveReply=false;lastReply=0;
  pollAt=millis();paintAt=pollAt+200;flashSlot=0xff;recordPhase=0;
  message="";messageUntil=0;
  drawBluetoothNowPlaying();
}

void serviceBluetoothNowPlaying(){
  if(uiView!=VIEW_BT_NOW_PLAYING||mediaVolumeOverlayVisible)return;
  using namespace BtNowPlayingPanel;
  if(directCoreUsable()&&!bluetoothNowPlayingAvailable()){
    transitionToHome();return;
  }
  const uint32_t now=millis();
  bool updated=false;
  if(bluetoothNowPlayingAvailable()&&int32_t(now-pollAt)>=0){
    pollAt=now+900;
    uint8_t raw[ReplyBytes]{};
    if(picoRadioExchange(true,NowPlaying,raw,sizeof(raw))&&track.accept(raw,sizeof(raw),millis())){
      haveReply=true;lastReply=millis();updated=true;
    }
  }
  if(haveReply&&uint32_t(now-lastReply)>=3500&&int32_t(now-lastReply)>=0){
    haveReply=false;track={};updated=true;
  }
  if(flashSlot!=0xff&&int32_t(now-flashUntil)>=0){flashSlot=0xff;updated=true;}
  if(message[0]&&int32_t(now-messageUntil)>=0){message="";updated=true;}
  if(int32_t(now-paintAt)>=0){
    paintAt=now+200;
    if(track.playing()){recordPhase=(recordPhase+1)&7;updated=true;}
  }
  if(updated)paint();
}

static void sendBluetoothControl(uint8_t slot,uint8_t command){
  using namespace BtNowPlayingPanel;
  if(mediaVolumeOverlayVisible)dismissMediaVolumeOverlay(false);
  const uint32_t now=millis();
  if(bluetoothNowPlayingAvailable()&&track.ready()&&haveReply&&uint32_t(now-lastReply)<3500){
    if(command&&picoRadioExchange(false,Remote,&command,1)){
      flashSlot=slot;flashUntil=millis()+320;pollAt=millis()+160;
      message="";messageUntil=0;
    }else{
      message="Control unavailable";messageUntil=millis()+1000;
    }
  }else{
    message="Phone controls unavailable";messageUntil=now+1000;
  }
  // After an overlay the body alone would leave the header black.
  drawBluetoothNowPlaying();
}

bool rotateBluetoothNowPlaying(int detents){
  if(uiView!=VIEW_BT_NOW_PLAYING)return false;
  const bool overlay=mediaVolumeOverlayVisible;
  if(overlay)dismissMediaVolumeOverlay(false);
  BtNowPlayingPanel::controls.turn(detents);
  if(overlay)drawBluetoothNowPlaying();
  else BtNowPlayingPanel::paint();
  return true;
}

bool pressBluetoothNowPlaying(){
  if(uiView!=VIEW_BT_NOW_PLAYING)return false;
  const auto &controls=BtNowPlayingPanel::controls;
  sendBluetoothControl(controls.focus,controls.encoderPress());
  return true;
}

bool dispatchBluetoothNowPlaying(UiAction action){
  if(uiView!=VIEW_BT_NOW_PLAYING)return false;
  uint8_t slot=0xff;
  switch(action){
    case ACT_LEFT:case ACT_MEDIA_PREVIOUS:slot=0;break;
    case ACT_SELECT:case ACT_MEDIA_PLAY_PAUSE:slot=1;break;
    case ACT_RIGHT:case ACT_MEDIA_NEXT:slot=2;break;
    case ACT_NAV_UP:changeVolume(1);return true;
    case ACT_NAV_DOWN:changeVolume(-1);return true;
    case ACT_MUTE:
      if(toggleUserMuteCurrent())showMediaVolumeOverlay();
      else showToast("DSPi busy");
      return true;
    case ACT_HOME:case ACT_BACK:transitionToHome();return true;
    case ACT_MENU_TOGGLE:enterPage(PAGE_MAIN);return true;
    case ACT_VISUALIZER_TOGGLE:toggleVisualizer();return true;
    case ACT_MEDIA_STOP:return true;
    default:return true;
  }
  sendBluetoothControl(slot,BtNowPlayingPanel::controls.remotePress(slot));
  return true;
}
