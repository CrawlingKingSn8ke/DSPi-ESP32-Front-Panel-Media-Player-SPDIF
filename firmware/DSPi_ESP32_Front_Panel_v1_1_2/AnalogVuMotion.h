#pragma once

#include <cmath>
#include <stdint.h>

namespace AnalogVuMotion {

constexpr int kWidth = 320, kHeight = 240, kBand = 8;
constexpr int kPivotX = 160, kPivotY = 232;
constexpr uint32_t kRenderMs = 33;

struct NeedleMotion {
  float db = -20;
  uint32_t at = 0;

  void seed(float value, uint32_t now) { db = value; at = now; }

  bool advance(uint32_t now, float target) {
    const uint32_t elapsed = now - at;
    if (elapsed < kRenderMs) return false;
    at = now;
    const float delta = target - db;
    if (std::fabs(delta) <= 0.02f) db = target;
    else {
      const float tauMs = delta > 0 ? 45.0f : 320.0f;
      const float spanMs = elapsed < 100 ? elapsed : 100;
      db += delta * (1.0f - std::exp(-spanMs / tauMs));
    }
    return true;
  }
};

struct Tip { int16_t x4 = 0, y4 = 0; };
inline bool sameTip(Tip a, Tip b) { return a.x4 == b.x4 && a.y4 == b.y4; }

// Subpixel centre and coverage used by both the renderer and the dirty map.
struct Row {
  int left = 0, right = 0; // Exclusive.
  float cx = 0, halfWidth = 0, tipCoverage = 0;

  static uint8_t coverage(float edge) {
    return edge <= 0 ? 0 : edge >= 1 ? 255 : uint8_t(edge*255 + .5f);
  }
  uint8_t body(int x) const {
    return coverage((halfWidth + .5f - std::fabs(x-cx))*tipCoverage);
  }
  uint8_t shadow(int x) const {
    return coverage((halfWidth + .55f - std::fabs(x-cx-1.2f))*tipCoverage*.32f);
  }
};

struct Stroke {
  float x, y, slope, widthScale;

  explicit Stroke(Tip p) : x(p.x4*.25f), y(p.y4*.25f),
      slope((kPivotX-x)/(kPivotY-y)), widthScale(std::sqrt(1+slope*slope)) {}

  Row row(int line) const {
    if (line < int(y) || line > kPivotY) return {};
    float distance = line-y;
    const float fade = distance < .5f ? distance+.5f : 1.0f;
    if (distance < 0) distance=0;
    const float centre=x+slope*distance;
    const float half=(.30f + .82f*distance/(kPivotY-y))*widthScale;
    const int left=int(std::floor(centre-half-1));
    const int right=int(std::ceil(centre+half+2.75f));
    return {left<0?0:left,right>kWidth?kWidth:right,centre,half,fade};
  }
};

struct Patch { int x, y, w, h; };
struct Span {
  int left = kWidth, right = 0;
  void add(Row row) {
    if (row.left>=row.right) return;
    if (row.left<left) left=row.left;
    if (row.right>right) right=row.right;
  }
};

template <typename Emit>
bool forPatches(Tip previous, Tip next, Emit emit) {
  if (sameTip(previous,next)) return false;
  const Stroke oldStroke(previous), newStroke(next);
  const int start = static_cast<int>(oldStroke.y<newStroke.y?oldStroke.y:newStroke.y);
  for (int y=(start/kBand)*kBand; y<=kPivotY; y+=kBand) {
    const int h = y+kBand<=kHeight ? kBand : kHeight-y;
    Span oldSpan, newSpan;
    for (int i=y;i<y+h;++i) {
      oldSpan.add(oldStroke.row(i));
      newSpan.add(newStroke.row(i));
    }
    if (oldSpan.left<oldSpan.right && newSpan.left<newSpan.right &&
        oldSpan.left<=newSpan.right && newSpan.left<=oldSpan.right) {
      const int x=oldSpan.left<newSpan.left?oldSpan.left:newSpan.left;
      const int r=oldSpan.right>newSpan.right?oldSpan.right:newSpan.right;
      emit(Patch{x,y,r-x,h});
    } else {
      if (oldSpan.left<oldSpan.right) emit(Patch{oldSpan.left,y,oldSpan.right-oldSpan.left,h});
      if (newSpan.left<newSpan.right) emit(Patch{newSpan.left,y,newSpan.right-newSpan.left,h});
    }
  }
  return true;
}

} // namespace AnalogVuMotion
