#pragma once

#include "DspiProtocolProfile.h"
#include "PanelControlMenus.h"
#include "SubSynth.h"
#include "TubeLimiter.h"

namespace DspiProtocol {
struct PagedHardwareRead {uint8_t legacy,page,opcode,legacySize,nativeSize,maxAddress;};
inline constexpr PagedHardwareRead PagedHardwareReads[]={
  {0xc1,4,0x10,1,1,3},{0x7d,4,0x11,1,1,3},
  {0xef,3,0x24,6,7,0},{0xe5,3,0x22,1,1,3},
  {0xf4,3,0x31,1,1,0},{0xf2,3,0x30,1,1,3},{0xee,3,0x32,8,4,0},
  {0x89,12,0x12,1,1,0},{0xff,12,0x11,1,1,0},{0xc3,12,0x10,1,1,1},
  {0xc5,12,0x20,1,1,0},{0xc7,12,0x21,1,1,0},{0xc9,12,0x22,1,1,0},
  {0x69,3,0x40,1,1,0},{0x6b,3,0x41,1,1,0},{0x6d,3,0x42,1,1,0},
  {0x6e,3,0x43,20,20,0},{0xcb,4,0x30,1,1,0},{0xcd,4,0x31,1,1,0},{0xce,4,0x32,8,8,0},
  {0x99,2,0x20,1,1,0}
};
inline bool pagedHardwareReadAllowed(const PanelControls::ChannelMap &m,const WireRequest &r){
  if(!r.get||!PanelControls::knownMap(m)||PanelControls::hasDedicatedPdm(m))return false;
  for(const auto &f:PagedHardwareReads)if(r.index==(f.page<<8)&&r.opcode==f.opcode&&r.length==f.nativeSize){
    if((f.legacy==0xc1||f.legacy==0x7d||f.legacy==0xf2)&&r.address>=m.stereoPairs)return false;
    if(m.inputs!=8&&((f.page==3&&f.opcode>=0x40)||(f.page==4&&f.opcode>=0x30)))return false;
    return r.address<=f.maxAddress;
  }
  return false;
}
inline bool pagedRadioAllowed(const WireRequest &r,const uint8_t *p){
  if(r.index!=0x0d00||r.address)return false;
  if(!r.get)return r.length==1&&p&&((r.opcode==0x26&&p[0]<=1)||
      (r.opcode==0x56&&(p[0]==4||p[0]==5||p[0]==6)));
  switch(r.opcode){
    case 0x14:return r.length==8;
    case 0x20:return r.length==33;
    case 0x22:return r.length==6;
    case 0x25:return r.length==40;
    case 0x26:return r.length==1;
    case 0x30:return r.length==68;
    case 0x40:return r.length==8;
    case 0x55:return r.length==4;
    case 0x57:return r.length==172;
    default:return false;
  }
}

struct PagedEffectField {uint8_t read,write,page,opcode,bytes;float min,max;};
inline constexpr PagedEffectField PagedEffectFields[]={
  {0x59,0x58,7,0x30,1,0,1},{0x5b,0x5a,7,0x31,4,40,100},{0x5d,0x5c,7,0x32,4,0,200},
  {0x5f,0x5e,8,0x10,1,0,1},{0x61,0x60,8,0x11,1,0,3},
  {0x63,0x62,8,0x12,4,500,2000},{0x65,0x64,8,0x13,4,0,15},
  {0xb5,0xb4,7,0x20,1,0,1},{0xb7,0xb6,7,0x21,4,0,100},
  {0xb9,0xb8,7,0x22,1,0,2},{0xbb,0xba,7,0x23,4,0,35},
  {0xbd,0xbc,7,0x24,1,0,1},{0xbf,0xbe,7,0x25,4,-96,0},
  {0x31,0x30,8,0x40,1,0,1},{0x33,0x32,8,0x41,4,30,300},
  {0x35,0x34,8,0x42,4,-24,12},{0x37,0x36,8,0x43,4,0,18},
  {0x39,0x38,8,0x44,4,0,100},{0x3b,0x3a,8,0x45,4,-60,0}
};
inline constexpr uint8_t PagedSubOpcodes[]={0x20,0x21,0x22,0x23,0x26,0x27,0x28,0x29,0x24,0x25,0x2a,0x2e};
static_assert(sizeof(PagedSubOpcodes)==SUB_PARAM_COUNT,"Sub synth mapping");

inline bool pagedEffectRequest(bool get,uint8_t legacy,uint16_t value,uint16_t len,WireRequest &r){
  if(len==4&&legacy==(get?TUBE_GET_REQUEST:TUBE_SET_REQUEST)&&value<=TUBE_MIX&&
     tubeBasicWritable(static_cast<TubeParam>(value))){
    r={get,uint8_t(0x60+value),0,0x0800,4};return true;
  }
  if(len==4&&legacy==LIMITER_REQUEST){
    if(get&&value==0x81){r={true,0x19,0,0x0700,4};return true;}
    if((value>>8)<8&&(value&255)<=LIMITER_LINK){
      r={get,uint8_t(0x10+(value&255)),uint16_t(value>>8),0x0700,4};return true;
    }
  }
  if(value||!legacy)return false;
  for(const auto &f:PagedEffectFields)
    if(legacy==(get?f.read:f.write)&&len==f.bytes){r={get,f.opcode,0,uint16_t(f.page<<8),len};return true;}
  for(unsigned i=0;i<SUB_PARAM_COUNT;++i){
    const auto &f=subSynthSpecs[i];
    if(legacy==(get?f.get:f.set)&&len==f.bytes){r={get,PagedSubOpcodes[i],0,0x0800,len};return true;}
  }
  return false;
}

inline bool pagedEffectAllowed(const PanelControls::ChannelMap &m,const WireRequest &r,const uint8_t *p){
  using PanelControlMenus::wireFloat;
  if(!PanelControls::knownMap(m)||PanelControls::hasDedicatedPdm(m)||(!r.get&&!p))return false;
  if(r.index==0x0700&&r.length==4){
    if(r.opcode==0x19)return r.get&&!r.address;
    if(r.opcode>=0x10&&r.opcode<=0x13)return r.address<m.outputs&&
        (r.get||limiterValid(static_cast<LimiterParam>(r.opcode-0x10),wireFloat(p)));
  }
  if(r.address)return false;
  for(const auto &f:PagedEffectFields)if(r.index==(f.page<<8)&&r.opcode==f.opcode&&r.length==f.bytes){
    if(r.get)return true;
    const float v=r.length==4?wireFloat(p):p[0];
    return v>=f.min&&v<=f.max;
  }
  if(r.index==0x0800){
    if(r.opcode>=0x60&&r.opcode<=0x6c&&r.length==4){
      const auto type=static_cast<TubeParam>(r.opcode-0x60);
      if(!tubeBasicWritable(type))return false;
      return r.get||(tubeValid(type,wireFloat(p))&&
        (type!=TUBE_MASK||wireFloat(p)<(1u<<m.outputs)));
    }
    for(unsigned i=0;i<SUB_PARAM_COUNT;++i)if(r.opcode==PagedSubOpcodes[i]&&r.length==subSynthSpecs[i].bytes){
      if(r.get)return true;
      const float v=r.length==4?wireFloat(p):r.length==2?float(p[0]|(uint16_t(p[1])<<8)):float(p[0]);
      return subSynthSpecs[i].set&&subSynthValid(static_cast<SubSynthParam>(i),v)&&
        (i!=SUB_MASK||v<(1u<<m.outputs));
    }
  }
  return false;
}

inline bool pagedSpectrumAllowed(const PanelControls::ChannelMap &m,const WireRequest &r,const uint8_t *p){
  if(r.index!=0x0900||!PanelControls::knownMap(m)||PanelControls::hasDedicatedPdm(m))return false;
  if(r.get){
    if(r.opcode==0x23)return r.length==82&&r.address<(m.inputs>m.outputs?m.inputs:m.outputs);
    return !r.address&&((r.opcode==0x20&&r.length==12)||(r.opcode==0x21&&r.length==16)||
                        (r.opcode==0x25&&r.length==24));
  }
  if(r.opcode!=0x20||r.address||r.length!=12||!p||p[0]!=3||p[1]>1||
     p[4]<8||p[4]>10||p[5]||p[6]!=120||p[7]||p[8]!=24||p[9]||p[10]||p[11])return false;
  const uint16_t mask=uint16_t(p[2]|uint16_t(p[3])<<8);
  return mask&&PanelControls::bitCount(mask)<=2&&
    !(mask&~((1u<<(p[1]?m.outputs:m.inputs))-1u));
}

inline bool pagedPanelAudioAllowed(const PanelControls::ChannelMap &m,const WireRequest &r,
                                  const uint8_t *p){
  using PanelControlMenus::wireFloat;
  if(!PanelControls::knownMap(m)||PanelControls::hasDedicatedPdm(m)||(!r.get&&!p))return false;
  const auto db=[&](const uint8_t *v){const float n=wireFloat(v);return n>=-60&&n<=0;};
  if(r.index==0x0600&&r.opcode==0x10){
    if(r.length!=16||!PanelControls::bandTarget({m.inputs,m.outputs,m.stereoPairs,true},r.address>>8,r.address&255))return false;
    if(r.get)return true;
    const bool xo=(r.address&255)>=20;
    return p[1]<=1&&(p[0]==0||(xo?PanelControls::xoType(p[0]):p[0]<=13))&&
      (p[0]==11||(!p[2]&&!p[3]))&&
      PanelControls::finite(wireFloat(p+4))&&PanelControls::finite(wireFloat(p+8))&&
      PanelControls::finite(wireFloat(p+12));
  }
  if(r.index!=0x0500)return false;
  if(r.opcode==0x10)
    return (r.address>>8)<m.inputs&&(r.address&255)<m.outputs&&r.length==8&&
      (r.get||(p[0]<=1&&p[1]<=1&&!p[2]&&!p[3]&&db(p+4)));
  if(r.opcode==0x31){
    if(r.address>=m.inputs+m.outputs)return false;
    if(r.get)return r.length==32;
    if(r.length<2||r.length>32||p[r.length-1])return false;
    return PanelControls::validStoredName(reinterpret_cast<const char*>(p),r.length-1);
  }
  if(r.address>=m.outputs)return false;
  if(r.opcode==0x20||r.opcode==0x22)return r.length==1&&(r.get||p[0]<=1);
  if(r.opcode==0x21)return r.length==4&&(r.get||db(p));
  if(r.opcode==0x23)return r.length==4&&(r.get||(wireFloat(p)>=0&&wireFloat(p)<=47));
  return false;
}

// Network admission is separate from local UART admission. The hub first
// checks the session's role and locking state using the upstream policy.
inline bool pagedLinkRuntimeAllowed(const PanelControls::ChannelMap &m,WireRequest r,const uint8_t *p){
  if((r.index&255)!=0&&(r.index&255)!=2)return false;
  r.index&=0xff00;
  if(!PanelControls::knownMap(m)||PanelControls::hasDedicatedPdm(m))return false;
  if(r.index==0x0900){
    if(r.get){
      if(r.opcode==0x24)return r.address<529&&r.length>0&&r.length<=256;
      return pagedSpectrumAllowed(m,r,nullptr);
    }
    if(r.address)return false;
    if(r.opcode>=0x28&&r.opcode<=0x2a)return r.length==0;
    if(r.opcode!=0x20||!p||r.length!=12||p[0]!=3||p[1]>1||p[4]<8||p[4]>10||
       p[5]||(p[9]&~1u)||p[10]||p[11])return false;
    const uint16_t mask=uint16_t(p[2]|uint16_t(p[3])<<8);
    return mask&&!(mask&~((1u<<(p[1]?m.outputs:m.inputs))-1u));
  }
  if(r.get)return false; // Remaining reads use the upstream read-class table.
  if(pagedEffectAllowed(m,r,p))return true;
  if(r.index==0x0600)return pagedPanelAudioAllowed(m,r,p);
  return r.index==0x0500&&(r.opcode==0x10||r.opcode==0x21||r.opcode==0x22||r.opcode==0x23||r.opcode==0x31)&&
    pagedPanelAudioAllowed(m,r,p);
}

// The menu controller retains its logical fields. Only this adapter knows
// both the legacy selector format and V38's record format.
template<class Wire>
PanelControlMenus::Reply exchangePagedPanelAudio(const PanelControls::ChannelMap &map,
    const PanelControlMenus::Frame &f, Wire wire){
  using namespace PanelControlMenus;
  Reply rejected{WireStatus::Rejected,0,{}};
  if(f.action||!map.writable)return rejected;
  WireRequest r{f.get,0,f.value,0x0500,f.length};
  uint8_t data[32]{};
  const uint8_t *payload=f.get?nullptr:f.bytes;
  uint8_t part=255;
  switch(f.request){
    case 0x43:
      if(!f.get||f.length!=4||(f.value&7)>5)return rejected;
      part=f.value&7;
      r={true,0x10,uint16_t((f.value&0xff00)|((f.value&255)>>3)),0x0600,16};
      break;
    case 0x42:
      if(f.get||(f.length!=16&&f.length!=18))return rejected;
      r={false,0x10,uint16_t(uint16_t(f.bytes[0])<<8|f.bytes[1]),0x0600,16};
      data[0]=f.bytes[2];data[1]=f.bytes[3];
      if(f.length==18&&data[0]==11){data[2]=f.bytes[16];data[3]=f.bytes[17];}
      memcpy(data+4,f.bytes+4,12);payload=data;
      break;
    case 0x70:case 0x71:
      if(f.length!=8||f.get!=(f.request==0x71))return rejected;
      r.opcode=0x10;
      if(!f.get){
        if(f.bytes[0]!=(f.value>>8)||f.bytes[1]!=(f.value&255))return rejected;
        data[0]=f.bytes[2];data[1]=f.bytes[3];memcpy(data+4,f.bytes+4,4);payload=data;
      }
      break;
    case 0x72:case 0x73:r.opcode=0x20;break;
    case 0x74:case 0x75:r.opcode=0x21;break;
    case 0x76:case 0x77:r.opcode=0x22;break;
    case 0x78:case 0x79:r.opcode=0x23;break;
    case 0x9b:case 0x9c:r.opcode=0x31;break;
    case 0xdc:case 0xdd:
      if(f.get!=(f.request==0xdd)||f.value||f.length!=1||(!f.get&&f.bytes[0]>1))return rejected;
      r.opcode=0x61;return wire(r,payload);
    default:
      if(f.get)for(const auto &h:PagedHardwareReads)if(h.legacy==f.request&&h.legacySize==f.length){
        const WireRequest read{true,h.opcode,f.value,uint16_t(h.page<<8),h.nativeSize};
        if(!pagedHardwareReadAllowed(map,read))return rejected;
        auto reply=wire(read,nullptr);
        if(reply.status!=WireStatus::Ok)return reply;
        if(reply.size!=h.nativeSize)return Reply{};
        if(f.request==0xef){
          const uint8_t count=reply.bytes[2];
          if(count>4||reply.bytes[1]>1)return Reply{};
          const uint8_t mask=reply.bytes[1]?uint8_t((1u<<count)-1):0;
          memmove(reply.bytes+2,reply.bytes+3,4);
          reply.bytes[1]=mask;reply.size=6;
        }else if(f.request==0xee){
          memmove(reply.bytes+4,reply.bytes,4);memset(reply.bytes,0,4);reply.size=8;
        }
        return reply;
      }
      return rejected;
  }
  if((f.request>=0x72&&f.request<=0x79&&f.get!=bool(f.request&1))||
     ((f.request==0x9b||f.request==0x9c)&&f.get!=(f.request==0x9c))||
     !pagedPanelAudioAllowed(map,r,payload))return rejected;
  Reply reply=wire(r,payload);
  if(reply.status!=WireStatus::Ok)return reply;
  if(reply.size!=(r.get?r.length:0))return Reply{};
  if(part<6){
    static constexpr uint8_t offset[]{0,4,8,12,1,2};
    static constexpr uint8_t width[]{1,4,4,4,1,2};
    memcpy(data,reply.bytes+offset[part],width[part]);
    memcpy(reply.bytes,data,4);reply.size=4;
  }else if(f.get&&f.request==0x71){
    reply.bytes[3]=reply.bytes[1];reply.bytes[2]=reply.bytes[0];
    reply.bytes[0]=f.value>>8;reply.bytes[1]=f.value&255;
  }
  return reply;
}
}
