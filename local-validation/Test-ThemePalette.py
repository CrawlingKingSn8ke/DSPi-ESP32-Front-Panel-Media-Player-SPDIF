"""Test saved RGB565 IDs and the actual colour picker drawing calls."""
import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--zig", type=Path, required=True)
args = parser.parse_args()
sketch = Path(__file__).resolve().parents[1] / "firmware/DSPi_ESP32_Front_Panel_v1_1_2"
source = (sketch / (sketch.name + ".ino")).read_text(encoding="utf-8")


def section(start, end):
    first = source.index(start)
    return source[first:source.index(end, first)]


fixture = r"""
#include "UiReadability.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using String=std::string;
enum { UI_W=320, FontSmall, FontMedium };
static int editInt;
static uint16_t uiMainText(){return 0xffff;}
static uint16_t uiDimText(){return 0x7bef;}
template<typename A,typename B,typename C> auto constrain(A n,B lo,C hi){
  return std::min<int>(hi,std::max<int>(lo,n));
}
struct Dot{int x,y,r;uint16_t colour;};
struct Canvas {
  std::vector<Dot> fills;
  void fillCircle(int x,int y,int radius,uint16_t c){fills.push_back({x,y,radius,c});}
  void drawCircle(int,int,int,uint16_t){}
} target,*canvas=&target;
struct Label{int y;String text;};
static std::vector<Label> labels;
static void drawFontCentred(int,int y,const String& text,uint16_t){labels.push_back({y,text});}
static void drawFontCentredGlowColour(int f,int y,const String& t,uint16_t c){drawFontCentred(f,y,t,c);}
enum {C_THEME_GREEN=0x97b5,C_THEME_AMBER=0xffb4,C_THEME_PINK=0xfd1e,
      C_WARM_WHITE=0xffbd,C_THEME_RED=0xfd14,C_CYAN=0x07ff};
"""
fixture += section("enum VuColourChoice", "struct ThemeSettingsRecord")
fixture += section("uint16_t themePaletteColour(uint8_t index)\n{", "void setDefaultSpectrumBarColours()")
fixture += section("String vuColourChoiceText(", "uint16_t uiMainText()")
fixture += section("uint16_t uiAnalogVuColourForChoice(", "uint16_t uiAnalogVuColour()")
fixture += section("void drawPaletteSwatchEditor(", "void drawMenuValue(")
fixture += r"""
int main(){
  const uint16_t original[]={
    0xffbd,0xdf9f,0xffff,0xfedb,0xfd14,0xf800,
    0xfed8,0xfe54,0xfce0,0xffdb,0xffb4,0xff60,
    0xe7fb,0xbff4,0x87e0,0xd7bb,0x9fb5,0x07ae,
    0xd79d,0x779c,0x06b9,0xd6ff,0x8cdf,0x015f,
    0xf6df,0xdd1f,0xc01f,0xfedf,0xfd1e,0xf81d};
  for(int id=0;id<30;++id)assert(themePaletteColour(id)==original[id]);
  bool seen[51]={};
  uint8_t id=PALETTE_WHITE;
  for(unsigned i=0;i<51;++i){
    assert(id<51 && !seen[id] && THEME_PALETTE_NAMES[id] && THEME_PALETTE_NAMES[id][0]);
    seen[id]=true;id=nextThemePalette(id,1,false);
  }
  assert(id==PALETTE_WHITE && nextThemePalette(id,1,false)==30);
  id=PALETTE_ROSE;
  for(unsigned i=0;i<45;++i){
    assert(id<30 ? id>=3 : id>=33);
    const uint8_t next=nextThemePalette(id,1,true);
    assert(nextThemePalette(next,-1,true)==id);id=next;
    assert(id!=PALETTE_ROSE || i==44);
  }
  assert(id==PALETTE_ROSE && !themeAccentAllowed(32) && themeAccentAllowed(33));
  editInt=PALETTE_WHITE;drawPaletteSwatchEditor(88);
  assert(target.fills.size()==7 && labels.size()==1 &&
         labels[0].text=="Pure White" && labels[0].y>target.fills.back().y);
  assert(vuColourChoiceText(VU_COLOUR_WARM_WHITE)=="White");
  assert(uiAnalogVuColourForChoice(VU_COLOUR_WARM_WHITE)==C_WARM_WHITE);
  target.fills.clear();labels.clear();editInt=6;drawAnalogVuSwatchEditor(88);
  assert(target.fills.size()==10 && labels.size()==1 && labels[0].text=="Tungsten");
  for(const auto& swatch:target.fills){
    assert(swatch.x-swatch.r>=0 && swatch.x+swatch.r<UI_W &&
           swatch.y+swatch.r<labels[0].y);
  }
  assert(vuColourChoiceText(static_cast<VuColourChoice>(7))=="Slate Blue");
  assert(vuColourChoiceText(static_cast<VuColourChoice>(8))=="Sage Green");
  puts("Theme: original RGB565 IDs, all 51 picker shades, accent scope and VU labels PASS");
}
"""

with tempfile.TemporaryDirectory() as folder:
    cpp = Path(folder) / "theme.cpp"
    app = Path(folder) / "theme.exe"
    cpp.write_text(fixture, encoding="utf-8")
    subprocess.run([str(args.zig), "c++", "-std=c++17", "-I", str(sketch),
                    str(cpp), "-o", str(app)], check=True)
    subprocess.run([str(app)], check=True)
