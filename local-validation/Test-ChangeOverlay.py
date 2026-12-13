"""Render the real change notifications against a recording canvas."""
import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--zig", type=Path, required=True)
args = parser.parse_args()
fw = Path(__file__).resolve().parents[1] / "firmware" / "DSPi_ESP32_Front_Panel_v1_1_2"
sketch = (fw / (fw.name + ".ino")).read_text(encoding="utf-8")
start = sketch.index("static bool presetOverlayNamePending") if "static bool presetOverlayNamePending" in sketch else sketch.index("void drawChangeOverlay()\n{")
end = sketch.index("void queueSourceChangeAfterPreset(InputSource source)\n{", start)
fixture = r"""
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "DspiProtocolProfile.h"
struct String : std::string {
  String()=default;
  String(const char *p):std::string(p){}
  explicit String(int n):std::string(std::to_string(n)){}
  String(std::string s):std::string(s){}
};
enum InputSource : uint8_t { SRC_USB, SRC_SPDIF };
enum { VIEW_HOME,VIEW_VISUALIZER,VIEW_FEATURE_CONFIRM,VIEW_CHANGE_OVERLAY,
       CHANGE_OVERLAY_PRESET=10,CHANGE_OVERLAY_SOURCE,FontSmall,FontMedium,FontLarge };
constexpr int UI_W=320, C_BLACK=0, UI_SOURCE_MIN_SCALE=68, CHANGE_OVERLAY_MS=1800;
static int uiView=VIEW_HOME,changeOverlayReturnView=VIEW_HOME,featureConfirmReturnView=VIEW_HOME,changeOverlayKind;
static uint8_t changeOverlayPreset;
static InputSource changeOverlaySource;
static bool queuedSourceOverlay;
static unsigned long changeOverlayUntil;
static struct {bool enabled=true;} retroTheme;
static unsigned long clockMs=100;
static unsigned long millis(){return clockMs;}
static bool paged=true, dspiRequestInFlight=false;
static bool directCoreUsable(){return paged;}
static void panelReadPagedInputNames(int){}
static unsigned reads=0;
static bool readDirectCoreBytes(const DspiProtocol::WireRequest &r,uint8_t *out){
  assert(dspiRequestInFlight&&r.get&&r.opcode==0x13&&r.index==0x0200&&r.address==0&&r.length==32);
  if(++reads==1)return false;
  std::memset(out,0,32);
  std::memcpy(out,"LS50 Meta",9);
  return true;
}
static String cleanDisplayText(const String &s,int){return s;}
static String presetName(uint8_t){return paged?"":"Legacy preset";}
static String sourceMenuText(InputSource){return "TV";}
static uint16_t uiMainText(){return 0xffff;}
static uint16_t uiAccent(){return 0x001f;}
static uint16_t uiAccentDark(){return 0x000f;}
static uint16_t blend565(int,int,int){return 0;}
static int16_t fontTextWidthKerned(int,const String &s){return int16_t(s.size()*20);}
static int16_t fontTextWidthScaledKerned(int f,const String &s,unsigned pct){return fontTextWidthKerned(f,s)*pct/100;}
static int16_t fontTextWidth(int f,const String &s){return fontTextWidthKerned(f,s);}
static String ellipsizeFontText(int,const String &s,int){return s;}
static unsigned uiSourceAnnouncementScale(int,int){return 100;}
struct Glyph {int font,y,colour,scale;std::string text;};
static std::vector<Glyph> glyphs;
static int divider;
static void drawBase(){glyphs.clear();divider=-1;}
static void drawTaperLine(int,int y,int,int,int){divider=y;}
static void drawFontTextScaledKerned(int f,int,int y,const String &s,int c,int pct){glyphs.push_back({f,y,c,pct,s});}
static void drawFontCentredGlowColour(int f,int y,const String &s,int c){glyphs.push_back({f,y,c,100,s});}
static void flushCanvasLocked(){}
SKETCH_DRAW
int main(){
  showPresetChangeOverlay(0);
  const bool firstRead=reads==1 && glyphs.front().text=="P1";
  clockMs+=150;
  RETRY_NAME
  const bool savedName=reads==2 && glyphs.back().text=="LS50 Meta";
  const auto presetHeader=glyphs.front();
  const int presetDivider=divider;
  showSourceChangeOverlay(SRC_SPDIF);
  const auto inputHeader=glyphs.front();
  const bool sameStyle=inputHeader.text=="Input" && inputHeader.font==presetHeader.font &&
      inputHeader.colour==presetHeader.colour && inputHeader.scale==presetHeader.scale &&
      inputHeader.y==presetHeader.y && divider==presetDivider && divider==58 &&
      glyphs.back().text=="TV";
  paged=false;
  showPresetChangeOverlay(0);
  const bool legacy=glyphs.back().text=="Legacy preset"&&reads==2;
  if(!firstRead||!savedName||!legacy)puts("FAIL: preset popup did not fetch or retain the correct saved name");
  if(!sameStyle)puts("FAIL: Input heading did not match the Preset heading and divider");
  return firstRead&&savedName&&legacy&&sameStyle?0:1;
}
"""
code = fixture.replace("SKETCH_DRAW", sketch[start:end]).replace(
    "RETRY_NAME", "servicePresetOverlayName();" if "void servicePresetOverlayName()" in sketch[start:end] else "")
with tempfile.TemporaryDirectory(prefix="dspi-overlay-") as temp:
    exe = Path(temp) / "overlay.exe"
    subprocess.run([str(args.zig.resolve()), "c++", "-std=c++17", "-I", str(fw),
                    "-x", "c++", "-", "-o", str(exe)], input=code, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("Change overlay: saved preset name, retry, legacy and matching input style PASS")
