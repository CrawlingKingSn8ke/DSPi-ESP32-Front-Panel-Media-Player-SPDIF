#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/PanelOutputLinks.h"
#include <cassert>
#include <cstdio>
using namespace PanelOutputLinks;
int main(){
  const Topology big{8,8,0xff}, small{2,4,0x0f};
  const Entry a=makePair(big,0,1), b=makePair(small,0,1);
  const uint8_t expected[24]={0,3,3,0,0xff,0x0f};
  assert(!memcmp(a.bytes,expected,24));
  assert(b.channels()==0x000c);
  assert(nextEnabled({8,8,0x85},0,2)==7);
  assert(nextEnabled({8,8,0x85},7,0)==2);
  assert(nextEnabled({8,8,1},0,0)==0xff);
  assert(!makePair({8,8,1},0,1).channels()&&!makePair(big,1,1).channels());
  Table table{};
  table.entries[3]=a;
  assert(validForSlot(big,table,3,a));
  assert(!validForSlot(big,table,4,a));
  assert(copyTouchesLink(big,table,0)&&copyTouchesLink(big,table,1)&&!copyTouchesLink(big,table,6));
  auto draft=a;
  draft.bytes[2]=Gain|Delay; draft.bytes[3]=Delay;
  draft.bytes[4]=draft.bytes[5]=0;
  assert(validForSlot(big,table,4,draft)); // Non-overlapping settings are allowed.
  draft.bytes[3]|=Mute;
  assert(!validForSlot(big,table,4,draft));
  auto partial=a; partial.bytes[2]=Eq; partial.bytes[4]=1; partial.bytes[5]=0;
  assert(validForSlot(big,table,3,partial)&&!simplePair(big,partial));
  assert(simplePair(big,a));
  auto mixed=a; mixed.bytes[0]=1;
  assert(!validForSlot(big,table,3,mixed));
  assert(validForSlot(big,table,3,{}));
  unsigned sends=0;
  Table live{};
  auto read=[&](unsigned slot,Entry &entry){entry=live.entries[slot];return true;};
  auto write=[&](unsigned slot,const Entry &entry){++sends;live.entries[slot]=entry;return true;};
  assert(commit(big,3,{},a,read,write)==CommitResult::Applied && sends==1);
  assert(commit(big,3,{},a,read,write)==CommitResult::Changed && sends==1);
  assert(commit(big,4,{},a,read,write)==CommitResult::Conflict && sends==1);
  auto lost=[&](unsigned,const Entry &){++sends;return false;};
  assert(commit(big,3,a,{},read,lost)==CommitResult::Unconfirmed && sends==2);
  assert(commit(big,3,a,{},read,write)==CommitResult::Applied && sends==3);
  for(auto &row:table.entries)row=a;
  assert(freeSlot(table)==-1);
  puts("Native output links: exact pair bytes, topology, conflict, and copy guards passed.");
}
