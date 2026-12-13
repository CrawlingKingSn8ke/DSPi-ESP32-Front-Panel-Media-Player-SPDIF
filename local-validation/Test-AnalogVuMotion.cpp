#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <vector>
#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/AnalogVuMotion.h"

using namespace AnalogVuMotion;

static void testIndependentMotion() {
  NeedleMotion m;
  m.seed(-20, 100);
  assert(!m.advance(132, 0));
  assert(m.advance(133, 0));
  const float first = m.db;
  assert(first > -20 && first < -5);
  assert(m.advance(166, 0));
  assert(m.db > first && m.db < 0);
  const float atPeak = m.db;
  assert(m.advance(199, -20));
  assert(m.db < atPeak && m.db > atPeak - 4);
  for (uint32_t now = 232; now <= 3037; now += 33) m.advance(now, -20);
  assert(m.db == -20);
  m.seed(-20, UINT32_MAX-15);
  assert(!m.advance(16, 5));
  assert(m.advance(17, 5));
}

static void testDirtyRegions() {
  constexpr int w = 320, h = 240;
  std::vector<int> face(w*h), lcd(w*h), expected(w*h), staged(w*h);
  for (int i=0;i<w*h;++i) face[i] = i%65521;
  const auto paint=[](std::vector<int>& raster, Tip tip) {
    Stroke s(tip);
    for (int y=0;y<h;++y) {
      const auto row = s.row(y);
      for (int x=row.left;x<row.right;++x) {
        if (row.body(x) || row.shadow(x)) raster[y*w+x]=-1;
      }
    }
  };
  const Tip a{18*4+1,109*4+2}, ignored{110*4,76*4}, b{241*4+3,82*4+2},
      c{302*4,113*4}, same{302*4,113*4};
  lcd=face; paint(lcd,a);
  Tip committed=a;
  // A skipped presentation must not change which pixels need erasing.
  assert(forPatches(committed,ignored,[](Patch){}));
  for (const auto next : {b,c,same,a}) {
    staged=face; paint(staged,next);
    int pixels=0, calls=0;
    const bool changed=forPatches(committed,next,[&](Patch p) {
      assert(p.x>=0 && p.y>=0 && p.x+p.w<=w && p.y+p.h<=h);
      assert(p.w>0 && p.h>0 && p.h<=8);
      ++calls; pixels+=p.w*p.h;
      for(int y=p.y;y<p.y+p.h;++y)
        for(int x=p.x;x<p.x+p.w;++x) lcd[y*w+x]=staged[y*w+x];
    });
    expected=staged;
    assert(lcd==expected);
    assert(changed==(committed.x4!=next.x4 || committed.y4!=next.y4));
    assert(changed ? (pixels>0 && pixels<w*h/5 && calls<=64) : pixels==0);
    committed=next;
  }
  const Stroke s({160*4,80*4});
  const auto tip=s.row(81), mid=s.row(170);
  assert(tip.body(160)>0 && mid.body(160)>tip.body(160));
  assert(mid.body(161)>0 && mid.body(161)<255);
  assert(mid.shadow(162)>0);
}

int main() {
  testIndependentMotion();
  testDirtyRegions();
  puts("Analogue VU: independent animation clock, idle skip, AA taper and dirty rect coverage PASS");
}
