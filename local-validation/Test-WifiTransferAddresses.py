"""Capture the text drawn by the real transfer screen without an LCD."""
import argparse
from pathlib import Path
import subprocess
import tempfile

p = argparse.ArgumentParser()
p.add_argument("--zig", type=Path, required=True)
args = p.parse_args()
fw = Path(__file__).resolve().parents[1] / "firmware/DSPi_ESP32_Front_Panel_v1_1_2"
source = (fw / (fw.name + ".ino")).read_text(encoding="utf-8")
start = source.index("static void drawWifiTransferLine(")
end = source.index("\n}", source.index("void drawWifiTransferScreen()\n{", start)) + 2
code = r'''
#include <algorithm>
#include <cassert>
#include <cstring>
#include <string>
#include <vector>
using String=std::string;
constexpr int UI_W=320;
struct FontDef{int advance;};
const FontDef FontMedium{16}, FontSmall{10}; // Retro advances
struct Line{const FontDef *font;int y;String text;};
std::vector<Line> lines;
int fontTextWidth(const FontDef &font,const String &s){return font.advance*s.size();}
int fontTextWidthScaledKerned(const FontDef &font,const String &s,int scale){return fontTextWidth(font,s)*scale/100;}
int uiSourceAnnouncementScale(int width,int maxWidth){return std::min(100,maxWidth*100/width);}
String ellipsizeFontText(const FontDef &font,const String &s,int width){
  return fontTextWidth(font,s)<=width?s:s.substr(0,width/font.advance-3)+"...";
}
void drawFontCentredGlowColour(const FontDef &f,int y,const String &s,int){lines.push_back({&f,y,s});}
void drawFontCentredGlow(const FontDef &f,int y,const String &s){drawFontCentredGlowColour(f,y,s,0);}
void drawFontTextScaledKerned(const FontDef &f,int,int y,const String &s,int,int){lines.push_back({&f,y,s});}
int uiMainText(){return 1;} int uiAccentDark(){return 2;} int uiAccent(){return 3;}
void drawBase(){lines.clear();} void drawTaperLine(int,int,int,int,int){}
String cleanDisplayText(const String &s,int n){return s.substr(0,n);}
bool flushCanvasTryLocked(unsigned){return true;}
uint32_t millis(){return 0;}
struct { char stationIp[16]{}; } wifiTransferSnapshot;
char wifiTransferUiSsid[24]="DSPi-Transfer-0000",wifiTransferUiPassword[24]="test-pass";
char wifiTransferUiIp[16]="192.168.4.1",wifiTransferUiStatus[96]="Ready for browser connection";
char wifiTransferUiProgress[96]="120 MiB free";
bool wifiTransferUiRedrawPending=false;
unsigned wifiTransferUiRedrawRetryAt=0;
enum class WifiTransferPhase{Active,ReleaseNormalAccess,ConfirmWriteAccess,RestoreNormalAccess,ValidateNormalAccess};
auto wifiTransferPhase=WifiTransferPhase::Active;
int uiView=0;constexpr int VIEW_WIFI_TRANSFER_ACTIVE=1;
PRODUCTION_RENDER
static const Line *findLine(const String &s){
  for (const auto &line:lines) if(line.text==s)return &line;
  return nullptr;
}
int main(){
  strcpy(wifiTransferSnapshot.stationIp,"192.168.123.254");
  strcpy(wifiTransferUiStatus,"Uploading track.flac");
  drawWifiTransferScreen();
  const auto ap=findLine("AP 192.168.4.1"),lan=findLine("LAN 192.168.123.254");
  assert(lan && ap && findLine("Open in browser"));
  assert(ap->font==&FontMedium && lan->font==&FontMedium && ap->y<lan->y);
  assert(fontTextWidth(*lan->font,lan->text)<=UI_W-8);
  assert(findLine("Uploading track.flac") && findLine("120 MiB free"));
  wifiTransferSnapshot.stationIp[0]=0;
  strcpy(wifiTransferUiStatus,"Home Wi-Fi lost");
  drawWifiTransferScreen();
  assert(findLine("AP 192.168.4.1")&&!findLine("LAN 192.168.123.254")&&findLine("Home Wi-Fi lost"));
}
'''.replace("PRODUCTION_RENDER", source[start:end])
with tempfile.TemporaryDirectory(prefix="dspi-transfer-address-") as temp:
    exe = Path(temp) / "test.exe"
    subprocess.run([str(args.zig.resolve()), "c++", "-std=c++17", "-x", "c++", "-", "-o", str(exe)], input=code, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("Wi-Fi Transfer: full-size direct AP and LAN addresses, status and progress PASS")
