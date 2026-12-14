"""Test the real Bluetooth page, controls and shared volume-card functions."""
import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--zig", type=Path, required=True)
args = parser.parse_args()
fw = Path(__file__).resolve().parents[1] / "firmware/DSPi_ESP32_Front_Panel_v1_1_2"
sketch = (fw / (fw.name + ".ino")).read_text(encoding="utf-8")
def body(name):
    start = sketch.index(f"void {name}\n{{")
    return sketch[start:sketch.index("\n}", start)+2]

fixture = r"""
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "BluetoothNowPlaying.h"
#include "DspiProtocolProfile.h"
#include "HomeVolumeDisplay.h"
using String=std::string;
using std::max;
using std::min;
enum { VIEW_HOME,VIEW_VISUALIZER,VIEW_FEATURE_CONFIRM,VIEW_MEDIA_NOW_PLAYING,VIEW_BT_NOW_PLAYING,VIEW_CHANGE_OVERLAY,VIEW_MENU };
enum { CHANGE_OVERLAY_PRESET };
enum InputSource : uint8_t {SRC_USB};
enum { PAGE_MAIN,VISUALIZER_SPECTRUM,FontMedium,FontSmall,UI_W=320,UI_H=240,C_BLACK=0,MEDIA_VOLUME_OVERLAY_MS=1000 };
enum UiAction {ACT_LEFT,ACT_RIGHT,ACT_SELECT,ACT_BACK,ACT_HOME,ACT_MENU_TOGGLE,
    ACT_VISUALIZER_TOGGLE,ACT_NAV_UP,ACT_NAV_DOWN,ACT_MUTE,ACT_MEDIA_PREVIOUS,
    ACT_MEDIA_NEXT,ACT_MEDIA_PLAY_PAUSE,ACT_MEDIA_STOP};
static int uiView=VIEW_HOME,featureConfirmReturnView=VIEW_HOME,visualizerPage=VISUALIZER_SPECTRUM,changeOverlayKind=0;
static constexpr int PAGE_SYSTEM=21;
static int menuPage=PAGE_MAIN, systemRedraws=0;
static void drawMenu(){++systemRedraws;}
static bool mediaVolumeOverlayVisible=false,bluetoothPhoneVolumeOverlay=false,directPagedUiDirty=false;
static unsigned long mediaVolumeOverlayUntil=0,clockMs=100;
static unsigned long millis(){return clockMs;}
static DspiProtocol::CoreStatus directPagedStatus;
static const struct {float volumeDb=-60,masterVolumeDb=-60;} dspi;
static const uint8_t homeVolumeDisplay=PanelHomeVolume::Master;
static bool directCoreUsable(){return true;}
static uint16_t uiAccentDark(){return 1;} static uint16_t uiMainText(){return 2;}
static uint16_t uiAccent(){return 3;} static uint16_t uiDimText(){return 4;}
static uint16_t blend565(int,int,int){return 5;}
static unsigned top=0,reads=0,volumeCards=0;
static int titleY=0,recordY=0,colonDots=0;
static std::vector<int> written;
static std::vector<String> labels;
static bool picoRadioExchange(bool get,uint8_t op,uint8_t *data,uint16_t n){
  if(get){
    assert(op==0x57&&n==172);++reads;
    data[0]=0x61;data[1]=1;
    data[165]=0xa1;data[166]=0x07; // 499968 ms duration
    data[168]=0x80;data[169]=0x1a;data[170]=0x06; // 400000 ms
    memcpy(data+4,"Walk of Life",12);return true;
  }
  assert(op==0x56&&n==1);written.push_back(data[0]);return true;
}
static struct Canvas {
  void fillRect(int x,int y,int w,int h,int color){if(x>250&&y>=176&&w==2&&h==2)++colonDots;}
  void drawCircle(int x,int y,int r,int color){if(x==66&&r==44)recordY=y;}
  template<class... T> void fillCircle(T...){}
  template<class... T> void drawLine(T...){}
  template<class... T> void drawFastHLine(T...){}
  template<class... T> void drawRoundRect(T...){}
  template<class... T> void fillRoundRect(T...){}
  template<class... T> void fillTriangle(T...){}
} screen,*canvas=&screen;
static void drawTopStatus(){++top;}
static void drawBase(){labels.clear();}
static void drawFontText(int,int,int,const String&s,int){labels.push_back(s);}
static void drawFontRight(int,int,int,const String&s,int){labels.push_back(s);}
static void drawWrappedMediaTitle(const String&s,int,int y,int,int){labels.push_back(s);titleY=y;}
static int16_t fontTextWidth(int,const String&s){return int16_t(s.size()*9);}
static String ellipsizeFontText(int,const String&s,int){return s;}
static String cleanDisplayText(const String&s,uint8_t){return s;}
static void drawTaperLine(int,int,int,int,int){}
static void flushCanvasLocked(){}
static void flushCanvasRegionLocked(int,int,int,int){}
static void drawVolumeNumber(int y){assert(y==72);++volumeCards;}
static bool toggleUserMuteCurrent(){return true;}
static void showToast(const char*){}
static void transitionToHome(){uiView=VIEW_HOME;}
static void enterPage(int){uiView=VIEW_HOME;}
static void toggleVisualizer(){}
static void presentUserVolumeChange();
static void changeVolume(float){presentUserVolumeChange();}
static void showSpectrumVolumeNotification(){}
static void showPresetChangeOverlay(uint8_t){}
static void showSourceChangeOverlay(InputSource){}
static void queueSourceChangeAfterPreset(InputSource){}
static void showMediaVolumeOverlay();
static void dismissMediaVolumeOverlay(bool redraw);
static void redrawCurrentView();
static float displayedVolumeDb();
#include "BluetoothNowPlayingPanel.inc"
static void redrawCurrentView(){if(uiView==VIEW_BT_NOW_PLAYING)drawBluetoothNowPlaying();}
ACTUAL_VOLUME
int main(){
  directPagedStatus.valid=true;
  directPagedStatus.source=7;
  directPagedStatus.userDb=-28;
  directPagedStatus.masterDb=-12;
  enterBluetoothNowPlaying();
  assert(uiView==VIEW_BT_NOW_PLAYING&&top==1);
  serviceBluetoothNowPlaying();
  assert(reads==1 && std::find(labels.begin(),labels.end(),"Walk of Life")!=labels.end());
  const bool layout=titleY<76&&recordY<128&&titleY>=68;
  const bool clock=colonDots>=2&&std::find(labels.begin(),labels.end(),"6")!=labels.end()&&
      std::find(labels.begin(),labels.end(),"40")!=labels.end();
  auto previous=directPagedStatus;
  publishPagedStatusChanges(previous);
  const bool baselineQuiet=volumeCards==0;
  directPagedStatus.userDb=-27;
  publishPagedStatusChanges(previous);
  const bool phoneOverlay=volumeCards==1&&mediaVolumeOverlayVisible&&bluetoothPhoneVolumeOverlay&&displayedVolumeDb()==-27;
  if(!layout||!clock||!baselineQuiet||!phoneOverlay){
    printf("FAIL layout=%d visible clock separator=%d steady volume quiet=%d phone popup=%d\n",
           layout,clock,baselineQuiet,phoneOverlay);return 1;
  }
  dismissMediaVolumeOverlay(true);
  assert(!bluetoothPhoneVolumeOverlay&&displayedVolumeDb()==-12);
  uiView=VIEW_MENU;menuPage=PAGE_SYSTEM;
  previous=directPagedStatus;directPagedStatus.masterDb=-15;
  publishPagedStatusChanges(previous);
  assert(systemRedraws==1);
  previous=directPagedStatus;directPagedStatus.masterDb=-12;
  uiView=VIEW_BT_NOW_PLAYING;publishPagedStatusChanges(previous);
  assert(systemRedraws==1);
  assert(rotateBluetoothNowPlaying(-1) && written.empty());
  assert(pressBluetoothNowPlaying() && written==std::vector<int>{5});
  assert(dispatchBluetoothNowPlaying(ACT_SELECT) && written.back()==6);
  assert(dispatchBluetoothNowPlaying(ACT_RIGHT) && written.back()==4);
  assert(dispatchBluetoothNowPlaying(ACT_LEFT) && written.back()==5);
  dispatchBluetoothNowPlaying(ACT_NAV_UP);
  assert(mediaVolumeOverlayVisible&&uiView==VIEW_BT_NOW_PLAYING&&volumeCards==2);
  dispatchBluetoothNowPlaying(ACT_NAV_DOWN);
  assert(volumeCards==3&&mediaVolumeOverlayVisible);
  clockMs+=1500;
  serviceBluetoothNowPlaying();
  assert(reads==1);
  dismissMediaVolumeOverlay(true);
  assert(!mediaVolumeOverlayVisible&&uiView==VIEW_BT_NOW_PLAYING);
  assert(pressBluetoothNowPlaying() && written.back()==5);
  const auto beforeSwitch=written.size();
  directPagedStatus.source=0;
  assert(dispatchBluetoothNowPlaying(ACT_RIGHT)&&written.size()==beforeSwitch);
  dispatchBluetoothNowPlaying(ACT_BACK);
  assert(uiView==VIEW_HOME);
  serviceBluetoothNowPlaying();
  assert(reads==1);
  puts("Bluetooth view: common header, metadata, encoder, remote and volume return PASS");
}
"""
functions = ["publishPagedStatusChanges(const DspiProtocol::CoreStatus &previous)",
             "presentUserVolumeChange()", "drawMediaVolumeOverlay(bool partial)",
             "showMediaVolumeOverlay()", "dismissMediaVolumeOverlay(bool redraw)"]
volume_start=sketch.index("float displayedVolumeDb()\n{")
volume_end=sketch.index("\n}",volume_start)+2
code = fixture.replace("ACTUAL_VOLUME", "\n".join(map(body, functions))+"\n"+sketch[volume_start:volume_end])
with tempfile.TemporaryDirectory(prefix="dspi-bt-ui-") as temp:
    exe = Path(temp) / "bt-ui.exe"
    subprocess.run([str(args.zig.resolve()), "c++", "-std=c++17", "-UNDEBUG", "-I", str(fw),
                    "-x", "c++", "-", "-o", str(exe)], input=code, text=True, check=True)
    subprocess.run([str(exe)], check=True)
