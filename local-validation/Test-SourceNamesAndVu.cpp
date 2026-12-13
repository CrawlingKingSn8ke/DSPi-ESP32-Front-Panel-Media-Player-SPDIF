#include <cassert>
#include <cstring>
#include <cstdio>
#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/SourceNames.h"
#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/DspiProtocolProfile.h"
#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/UiReadability.h"
using namespace PanelControlMenus;
static Reply sourceRead(void *,const Frame &f){
  assert(f.get&&f.length==32);
  Reply r{};r.status=WireStatus::Ok;r.size=32;
  const char *s=f.value==7?"BT":f.value==2?"MP":f.value==1?"TV":"PC";
  memcpy(r.bytes,s,strlen(s));return r;
}
int main(){
  SourceNames cache;
  assert(cache.refresh(1,sourceRead,nullptr)&&!strcmp(cache.name(1),"TV"));
  assert(cache.refresh(7,sourceRead,nullptr)&&!strcmp(cache.name(7),"BT"));
  uint8_t notice[40]{2,0x0f,0,0,7};
  memcpy(notice+8,"Phone",5);
  assert(!cache.notification(notice,40)); // Legacy cannot report BT.
  assert(cache.notification(notice,40,true)&&!strcmp(cache.name(7),"Phone"));
  assert(!cache.refresh(8,sourceRead,nullptr));
  const uint16_t peaks[]={4000,5000,12000,15000,20000,25000,28000,30000,6000,8000};
  auto in=DspiProtocol::meterTapPair(peaks,10,8,2,1u<<1,true);
  auto out=DspiProtocol::meterTapPair(peaks,10,8,2,1u<<8,false);
  assert(in.left==4000&&in.right==5000&&in.clipping);
  assert(out.left==6000&&out.right==8000&&out.clipping);
  assert(DspiProtocol::meterTapPair(peaks,10,8,1,2,true).right==0);
  assert(!DspiProtocol::meterTapPair(peaks,10,8,0,3,true).clipping);
  auto columns=uiListColumns(320,180,202);
  assert(columns.valueWidth==180&&columns.labelWidth==106);
  assert(uiListColumns(320,180).valueWidth==140);
  puts("Pico names including BT, independent VU taps and full-width IP rows PASS");
}
