#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace BluetoothNowPlaying {
inline constexpr uint16_t ReplyBytes=172;
inline constexpr uint8_t NowPlaying=0x57, Remote=0x56;
inline bool sourceAvailable(bool paged,uint8_t source){return paged&&source==7;}

struct Track {
  char title[64]{},artist[48]{},album[48]{};
  uint32_t duration=UINT32_MAX,position=UINT32_MAX,receivedAt=0;
  uint8_t flags=0,progressFlags=0,playStatus=255;
  bool ready() const{return (flags&1)!=0;}
  bool playing() const{return ready()&&((flags&0x20)&&playStatus!=255?playStatus==1:(flags&0x40)!=0);}
  bool hasProgress() const{return ready()&&duration&&duration!=UINT32_MAX&&position!=UINT32_MAX;}
  uint32_t elapsed(uint32_t now) const{
    if(!hasProgress())return 0;
    const uint64_t value=uint64_t(position)+((progressFlags&1)?uint32_t(now-receivedAt):0);
    return value<duration?uint32_t(value):duration;
  }
  bool accept(const uint8_t *raw,size_t length,uint32_t now){
    if(!raw||length!=ReplyBytes)return false;
    Track next{};
    next.flags=raw[0];next.playStatus=raw[1];next.progressFlags=raw[3];next.receivedAt=now;
    if(next.ready()){
      copyText(next.title,raw+4,sizeof(next.title));
      copyText(next.artist,raw+68,sizeof(next.artist));
      copyText(next.album,raw+116,sizeof(next.album));
      next.duration=le32(raw+164);
      next.position=le32(raw+168);
    }
    *this=next;
    return true;
  }
 private:
  static uint32_t le32(const uint8_t *p){
    return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);
  }
  static void copyText(char *out,const uint8_t *in,size_t capacity){
    size_t n=0;
    while(n+1<capacity&&in[n]){out[n]=in[n]<32?' ':char(in[n]);++n;}
    out[n]=0;
  }
};

struct Controls{
  uint8_t focus=1;
  void turn(int detents){
    const int destination=int(focus)+detents;
    focus=uint8_t(destination<0?0:destination>2?2:destination);
  }
  uint8_t encoderPress() const{return remotePress(focus);}
  uint8_t remotePress(uint8_t slot) const{
    static constexpr uint8_t commands[]={5,6,4};
    return slot<3?commands[slot]:0;
  }
};
}
