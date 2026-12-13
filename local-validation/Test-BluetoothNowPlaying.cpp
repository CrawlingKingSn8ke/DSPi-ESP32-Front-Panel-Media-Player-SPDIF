#include <cassert>
#include <cstdio>
#include <cstring>
#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/DspiPanelPagedAudio.h"
#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/BluetoothNowPlaying.h"

int main(){
  using namespace BluetoothNowPlaying;
  const DspiProtocol::WireRequest read{true,0x57,0,0x0d00,172};
  const DspiProtocol::WireRequest remote{false,0x56,0,0x0d00,1};
  const uint8_t next=4,invalid=7;
  assert(DspiProtocol::pagedRadioAllowed(read,nullptr));
  assert(DspiProtocol::pagedRadioAllowed(remote,&next));
  assert(!DspiProtocol::pagedRadioAllowed(remote,&invalid));
  assert(!DspiProtocol::pagedRadioAllowed({false,0x55,0,0x0d00,1},&next));

  uint8_t raw[172]{};
  raw[0]=0x61; raw[1]=1; raw[3]=1;
  memcpy(raw+4,"Walk of Life",12);
  memcpy(raw+68,"Dire Straits",12);
  memcpy(raw+116,"Brothers in Arms",16);
  raw[164]=0x10; raw[165]=0x27; // duration 10000 ms
  raw[168]=0x28; raw[169]=0x23; // current 9000 ms
  Track t{};
  assert(!t.accept(raw,171,50));
  assert(t.accept(raw,172,50));
  assert(t.ready() && t.playing() && t.hasProgress());
  assert(!strcmp(t.title,"Walk of Life") && !strcmp(t.artist,"Dire Straits"));
  assert(!strcmp(t.album,"Brothers in Arms") && t.elapsed(550)==9500);
  assert(t.elapsed(2050)==10000);
  raw[1]=2; raw[3]=0;
  assert(t.accept(raw,172,50) && !t.playing() && t.elapsed(2050)==9000);
  memset(raw+168,0xff,4);
  assert(t.accept(raw,172,50) && !t.hasProgress());
  raw[0]=0;
  assert(t.accept(raw,172,50) && !t.ready() && !t.title[0]);
  assert(!sourceAvailable(false,7) && !sourceAvailable(true,0) && sourceAvailable(true,7));

  Controls c{};
  assert(c.focus==1 && c.encoderPress()==6);
  c.turn(-1); assert(c.focus==0 && c.encoderPress()==5);
  assert(c.remotePress(1)==6 && c.focus==0);
  assert(c.remotePress(2)==4 && c.focus==0);
  c.turn(2); assert(c.focus==2 && c.encoderPress()==4);
  c.turn(5); assert(c.focus==2);
  puts("Bluetooth metadata, exact UART policy, encoder and remote mapping PASS");
}
