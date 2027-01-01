#pragma once
#include <cstdint>
#include <cstring>

namespace PanelOutputLinks {
constexpr unsigned Slots=12;
enum : uint8_t {Eq=1, Crossover=2, Gain=4, Mute=8, Delay=16};
struct Topology {uint8_t inputs,outputs,enabled;};
struct Entry {
  uint8_t bytes[24]{};
  uint16_t channels() const {return uint16_t(bytes[0]|uint16_t(bytes[1])<<8);}
  uint16_t bands() const {return uint16_t(bytes[4]|uint16_t(bytes[5])<<8);}
};
struct Table {Entry entries[Slots]{};};

inline uint16_t outputBit(Topology t,unsigned out) {
  return out<t.outputs&&out<8&&t.inputs+out<16 ? uint16_t(1u<<(t.inputs+out)) : 0;
}
inline uint16_t enabledMask(Topology t) {
  uint16_t mask=0;
  for(unsigned out=0;out<t.outputs&&out<8;++out)if(t.enabled&(1u<<out))mask|=outputBit(t,out);
  return mask;
}
inline uint8_t nextEnabled(Topology t,uint8_t current,uint8_t omit) {
  if(!t.outputs||t.outputs>8)return 0xff;
  for(unsigned i=1;i<=t.outputs;++i){
    const uint8_t output=(current+i)%t.outputs;
    if(output!=omit&&(enabledMask(t)&outputBit(t,output)))return output;
  }
  return 0xff;
}
inline Entry makePair(Topology t,unsigned a,unsigned b) {
  const auto left=outputBit(t,a),right=outputBit(t,b);
  const uint16_t mask=left|right;
  if(!left||!right||a==b||(mask&~enabledMask(t)))return {};
  Entry result{};
  result.bytes[0]=uint8_t(mask);result.bytes[1]=uint8_t(mask>>8);
  result.bytes[2]=Eq|Crossover;
  result.bytes[4]=0xff;result.bytes[5]=0x0f;
  return result;
}
inline bool simplePair(Topology t,const Entry &e) {
  const auto mask=e.channels();
  if(!mask||(mask&~enabledMask(t)))return false;
  const auto others=uint16_t(mask&(mask-1));
  return others&&!(others&(others-1))&&(!(e.bytes[2]&Eq)||e.bands()==0x0fff);
}
inline bool validForSlot(Topology t,const Table &table,unsigned slot,const Entry &e) {
  if(slot>=Slots)return false;
  const auto mask=e.channels();
  if(!mask){const Entry blank{};return memcmp(e.bytes,blank.bytes,sizeof e.bytes)==0;}
  constexpr auto allowed=Eq|Crossover|Gain|Mute|Delay;
  if((mask&~enabledMask(t))||!(mask&(mask-1))||!(e.bytes[2])||(e.bytes[2]&~allowed)||
     (e.bytes[3]&~(e.bytes[2]&(Gain|Delay)))||(e.bands()&~0x0fffu)||
     bool(e.bands())!=bool(e.bytes[2]&Eq)||e.bytes[6]||e.bytes[7]||e.bytes[23])return false;
  for(unsigned i=0;i<Slots;++i){
    const auto &other=table.entries[i];
    if(i!=slot&&(other.channels()&mask)&&
       ((other.bytes[2]&e.bytes[2]&~Eq)||(other.bands()&e.bands())))return false;
  }
  return true;
}
inline int freeSlot(const Table &table) {
  for(unsigned i=0;i<Slots;++i)if(!table.entries[i].channels())return int(i);
  return -1;
}
inline bool copyTouchesLink(Topology t,const Table &table,unsigned output) {
  for(const auto &entry:table.entries)if(entry.channels()&outputBit(t,output))return true;
  return false;
}

enum class CommitResult {Applied, Changed, Conflict, Unconfirmed, ReadUnavailable};
// The caller must serialize its own transport jobs and fence both callbacks
// to the same device/preset generation. DSPi has no compare-and-set opcode.
// Check the baseline at the last possible point; never replay a lost SET.
template<class Read,class Write>
CommitResult commit(Topology t,unsigned slot,const Entry &baseline,const Entry &desired,Read read,Write write) {
  if(slot>=Slots)return CommitResult::Conflict;
  Table live{};
  for(unsigned i=0;i<Slots;++i)if(i!=slot&&!read(i,live.entries[i]))return CommitResult::ReadUnavailable;
  if(!read(slot,live.entries[slot]))return CommitResult::ReadUnavailable;
  if(memcmp(live.entries[slot].bytes,baseline.bytes,24))return CommitResult::Changed;
  if(!validForSlot(t,live,slot,desired))return CommitResult::Conflict;
  if(!memcmp(baseline.bytes,desired.bytes,24))return CommitResult::Applied;
  write(slot,desired); // Whether ACK arrived or not, only exact readback confirms state.
  Entry after{};
  return read(slot,after)&&!memcmp(after.bytes,desired.bytes,24)
      ? CommitResult::Applied : CommitResult::Unconfirmed;
}
}
