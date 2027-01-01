#include <HardwareSerial.h>
#include <atomic>
#include <cstdio>
#include "../firmware/DSPi_ESP32_Front_Panel_v1_1_2/DspiLinkTransport.h"

using namespace DspiLink;
static HardwareSerial uart;
static std::atomic<bool> paged{false};
static std::atomic<bool> finalWire{false};
static std::atomic<bool> held{false}, releaseRead{false};
static std::atomic<bool> malformedName{true};
static std::atomic<unsigned> firstId{0}, v38Headers{0}, invalidWrites{0};
static std::atomic<unsigned> shortNames{0};
static std::atomic<uint8_t> pagedMute{1};
static std::atomic<uint8_t> loudness{0};
static std::atomic<uint8_t> source{0}, preset{0};
static std::atomic<unsigned> volumeWrites{0};
static std::atomic<uint8_t> btRemoteAction{0};
static unsigned legacyNotices=0, blockedNotices=0, pagedNotices=0;
static void injectNotice(uint8_t sequence) {
  std::vector<uint8_t> n={0xa5,0x40,0,8,0,2,3,0,sequence,8,0,0,0};
  const auto crc=dspi_crc16_update(0xffff,n.data()+1,n.size()-1);
  n.push_back(uint8_t(crc));n.push_back(uint8_t(crc>>8));uart.inject(n);
}
static void checkNotice(const uint8_t* n,uint16_t len) {
  if(len==8 && n[3]==1)++legacyNotices;
  else if(len==8 && n[3]==3)++pagedNotices;
  else ++blockedNotices;
}

static void answer(const std::vector<uint8_t> &request) {
  const auto id=unsigned(request[6])*256+request[2];
  if(id==0x0075){held=true;while(!releaseRead)vTaskDelay(1);}
  unsigned unset=0;firstId.compare_exchange_strong(unset,id);
  const bool get=request[1]==2;
  uint8_t status=0;
  std::vector<uint8_t> data;
  if (!get) {
    if(paged && id==0x0561 && request[7]==1 && request.size()>10) pagedMute=request[9];
    else if(paged&&id==0x0730&&request[7]==1&&request.size()>10)loudness=request[9];
    else if(paged&&id==0x0560&&(request[5]==0||request[5]==2)&&request[7]==4)++volumeWrites;
    else if(paged&&id==0x0310&&request[7]==1&&request.size()>10)source=request[9];
    else if(paged&&id==0x0211&&!request[7]&&request[3]<10)preset=request[3];
    else if(paged&&id==0x0d56&&request[7]==1&&request.size()>10)btRemoteAction=request[9];
    else ++invalidWrites;
  }
  if(id==0x0110) {
    if(paged)data={'D','S','P','i',1,0,13,0,64,0,0,1,0,0,0,0};else status=2;
  }else if(paged){
    if(id==0x0120)data={1,1,0x17,8,1,7,uint8_t(finalWire?0:3)};
    else if(id==0x0240){data={38,1,16,8,8,12,0x20,0x17,1,0,0x17,0,0,0,0,0};
      if((request[7]|(unsigned(request[8])<<8))==5920)data.resize(5920);
      ++v38Headers;}
    else if(id==0x0121){const char serial[]="ABCDEF9876543210";data.assign(serial,serial+16);}
    else if(id==0x0124){
      const bool shortName=malformedName;
      data.resize(shortName?31:32);const char name[]="Work DSPi";std::copy(name,name+sizeof(name),data.begin());
      injectNotice(2);
      if(shortName)++shortNames;
    }
    else if(id==0x0b12)data={0,1,0,0,0,0,0,0};
    else if(id==0x0b10)data={1,17,16,1,0,0xc2,1,0};
    else if(id==0x0561){if(get)data={pagedMute.load()};}
    else if(id==0x0730){if(get)data={loudness.load()};}
    else if(id==0x0560||id==0x0310||id==0x0211){}
    else if(id==0x0d56&&!get){}
    else if(id==0x0d57&&get){data.resize(172);data[0]=0x61;data[171]=0x7f;}
    else if(id==0x0221&&get&&finalWire){data.resize(16);data[8]=0x40;}
    else if(id==0x0e10&&get&&finalWire){data.resize(24);}
    else status=0x10;
    if(id==0x0240&&finalWire){
      data={42,1,16,8,8,12,0x3c,0x16,1,0,0x17,0,0,0,0,0};
      if((request[7]|(unsigned(request[8])<<8))==5692)data.resize(5692);
    }
  }else if(id==0x007f)data={1,1,0x16,9,1,6,0};
  else if(id==0x007e){const char serial[]="0123456789ABCDEF";data.assign(serial,serial+16);}
  else if(id==0x00f9)data={1,1,0,0,0,0,0,0};
  else if(id==0x00f6)data={1,17,16,1,0,0xc2,1,0};
  else status=2;
  std::vector<uint8_t> packet={0xa5,uint8_t(get?0x82:0x81),status,uint8_t(data.size()),uint8_t(data.size()>>8)};
  packet.insert(packet.end(),data.begin(),data.end());
  const auto crc=dspi_crc16_update(0xffff,packet.data()+1,packet.size()-1);
  packet.push_back(uint8_t(crc));packet.push_back(uint8_t(crc>>8));uart.inject(packet);
}

template<class Condition> static bool waitUntil(Condition condition,uint32_t timeout){
  const auto end=millis()+timeout;
  do { if(condition())return true;vTaskDelay(2); }while(int32_t(end-millis())>0);
  return false;
}

int main(){
  Broker broker;
  TransportRequest waiting{};
  const uint8_t off=0;
  waiting.pagedLocal=true;
  waiting.request={false,0x61,0,0x0500,1,&off};
  LinkTicket waitingTicket{};
  if(broker.submit(waiting,waitingTicket)!=LinkAdmission::Accepted ||
      broker.abandon(waitingTicket) || broker.take()!=nullptr ||
      broker.submit(waiting,waitingTicket)!=LinkAdmission::Accepted ||
      broker.take()==nullptr || !broker.abandon(waitingTicket) ||
      !broker.cancelled(waitingTicket)){
    puts("FAIL local timeout queue cancellation");
    return 1;
  }
  broker.finish(waitingTicket);
  auto valid=[](bool get,uint16_t id,uint16_t len,const uint8_t* ptr=nullptr){
    return Broker::validPayload({get,uint8_t(id),0,uint16_t(id&0xff00),len,ptr});
  };
  uint8_t blob[8192]{};
  if(!valid(true,0x0d54,256)||valid(true,0x0d54,257)||
     !valid(true,0x0240,5920)||valid(true,0x0240,5921)||
     !valid(false,0x0240,5920,blob)||valid(false,0x0240,5919,blob)||
     valid(false,0x0240,5920)||valid(false,0x05a1,128,blob)||
     !valid(false,0x00a1,6000,blob)||valid(true,0x00a1,256)||
     !valid(true,0x00a0,6000)||valid(true,0x01a0,6000)||
     Broker::validPayload({false,0x40,1,0x0200,5920,blob})){
    puts("FAIL UART payload boundary and full-ID bulk routing");
    return 1;
  }
  if(link_policy_class(link_policy_command_id(0x7f,2),true)!=LINK_CLASS_READ ||
     link_policy_class(link_policy_command_id(0x7f,0x0102),true)!=LINK_CLASS_CONFIG ||
     link_policy_class(link_policy_command_id(0x10,0x0900),true)!=LINK_CLASS_READ ||
     link_policy_class(link_policy_command_id(0x10,0x0900),false)!=LINK_CLASS_CONFIG ||
     link_policy_class(link_policy_command_id(0x10,0x0200),false)!=LINK_CLASS_CONTROL ||
     link_policy_class(link_policy_command_id(0x30,0x0102),false)!=LINK_CLASS_CONFIG){
    puts("FAIL page-aware role policy");
    return 1;
  }
  uart.device=answer;
  if(!beginTransport(uart))return 1;
  const bool attached=waitUntil([]{return transportStatus().present;},3000);
  injectNotice(1);
  const bool legacyNoticePassed=waitUntil([] {
    serviceTransport(checkNotice,nullptr);return legacyNotices==1;
  },1000);
  const auto legacyGeneration=transportStatus().generation;
  TransportRequest request{};
  request.owner=LinkOwner::Network;
  request.session=0xffff;
  const uint8_t bytes[4]{};
  request.request={false,0x60,0,0x0502,4,bytes};
  LinkTicket ticket{};
  const auto blocked=submit(request,ticket)==LinkAdmission::Invalid;
  request.request={true,0x75,0,2,4,nullptr};
  const auto readQueued=submit(request,ticket)==LinkAdmission::Accepted;
  const auto readHeld=waitUntil([]{return held.load();},1000);
  request.request={false,0xda,0,2,4,bytes};
  const auto writeQueued=submit(request,ticket)==LinkAdmission::Accepted;
  paged=true;
  releaseRead=true;
  const auto detached=waitUntil([]{
    serviceTransport(checkNotice,nullptr);return shortNames.load()>=2&&!transportStatus().present;
  },6000);
  const bool rejected=detached&&!transportStatus().pagedIdentityKnown;
  malformedName=false;
  const auto identified=waitUntil([] {
    serviceTransport(checkNotice,nullptr);return transportStatus().pagedIdentityKnown;
  },6000);
  const auto candidate=transportStatus();
  const bool candidateValid=identified&&!candidate.present&&
      !strcmp(candidate.pagedIdentity.serial,"ABCDEF9876543210")&&
      !strcmp(candidate.pagedIdentity.board_name,"Work DSPi")&&
      candidate.pagedIdentity.notify_enabled&&candidate.pagedIdentity.configured_baud==115200&&
      candidate.pagedIdentity.platform[3]==8;
  const bool privateUntilReady=submit(request,ticket)==LinkAdmission::Offline;
  uint8_t readback=0xff,unmute=0;
  dspi_reply_t local{};
  const dspi_request_t getMute{true,0x61,0,0x0500,1,nullptr};
  const dspi_request_t setMute{false,0x61,0,0x0500,1,&unmute};
  auto exchange=[&](const dspi_request_t& r) {
    LinkAdmission a=LinkAdmission::Busy;
    waitUntil([&] {
      serviceTransport(checkNotice,nullptr);
      a=executePagedLocal(r,candidate.generation,&readback,1,local);
      return a!=LinkAdmission::Busy;
    },600);
    if(r.request==0x61 && (a!=LinkAdmission::Accepted || local.kind!=DSPI_REPLY_ANSWERED || local.status))
      std::printf("paged mute get=%d admission=%d kind=%d status=%u length=%u\n",
                  r.is_get,int(a),int(local.kind),unsigned(local.status),unsigned(local.length));
    return a;
  };
  const auto wrongGeneration=executePagedLocal(setMute,candidate.generation-1,&readback,1,local);
  const auto disallowed=exchange({false,0x30,0,0x0100,0,nullptr});
  const bool acceptedRead=exchange(getMute)==LinkAdmission::Accepted&&
      local.kind==DSPI_REPLY_ANSWERED&&!local.status&&local.length==1&&readback==1;
  const bool acceptedSet=exchange(setMute)==LinkAdmission::Accepted&&
      local.kind==DSPI_REPLY_ANSWERED&&!local.status;
  const bool confirmed=exchange(getMute)==LinkAdmission::Accepted&&
      local.kind==DSPI_REPLY_ANSWERED&&!local.status&&local.length==1&&readback==0;
  injectNotice(3);
  const bool pagedNoticePassed=waitUntil([]{
    serviceTransport(checkNotice,nullptr);return pagedNotices==1;
  },1000);
  serviceTransport(checkNotice,nullptr);
  paged=false;
  const auto reattached=waitUntil([&]{return transportStatus().present&&transportStatus().generation>legacyGeneration;},6000);
  requestStop();
  const auto stoppedCleanly=waitUntil([]{return finishTransportStop();},2000);
  if(!attached||firstId!=0x0110||!blocked||!readQueued||!readHeld||!writeQueued||
      !detached||!rejected||!candidateValid||!privateUntilReady||
      !reattached||!stoppedCleanly||!legacyNoticePassed||!pagedNoticePassed||blockedNotices||invalidWrites||
      wrongGeneration!=LinkAdmission::Offline||disallowed!=LinkAdmission::Invalid||
      !acceptedRead||!acceptedSet||!confirmed){
    std::printf("FAIL first=%04x attach=%d block=%d detach=%d reattach=%d stop=%d writes=%u\n",
                firstId.load(),attached,blocked,detached,reattached,stoppedCleanly,invalidWrites.load());
    std::printf("candidate=%d private=%d notices=%u stale=%d disallowed=%d read=%d set=%d confirm=%d mute=%u\n",
                candidateValid,privateUntilReady,blockedNotices,int(wrongGeneration),int(disallowed),
                acceptedRead,acceptedSet,confirmed,unsigned(pagedMute.load()));
    return 1;
  }
  paged=true;
  if(!beginTransport(uart,true) || !waitUntil([]{
      const auto s=transportStatus();return s.present&&s.pagedIdentityKnown;
  },4000)) {puts("FAIL bench attachment");return 1;}
  request.request={false,0x30,0,0x0100,0,nullptr};
  if(submit(request,ticket)!=LinkAdmission::Invalid) {puts("FAIL bench accepted bootloader command");return 1;}
  request.request={true,0x75,0,2,4,nullptr};
  if(submit(request,ticket)!=LinkAdmission::Invalid) {puts("FAIL bench accepted legacy command");return 1;}
  request.request={true,0x40,0,0x0200,5920,nullptr};
  if(submit(request,ticket)!=LinkAdmission::Accepted) {puts("FAIL bench snapshot");return 1;}
  static bool blobReceived=false;
  if(!waitUntil([]{
      serviceTransport(nullptr,[](uint32_t,const dspi_reply_t &r){
        blobReceived=r.kind==DSPI_REPLY_ANSWERED&&r.status==0&&r.length==5920&&r.payload[0]==38;
      });
      return blobReceived;
  },4000)) {puts("FAIL bench snapshot reply");return 1;}
  uint8_t muteOn=1;
  const uint8_t quieter[]={0,0,0x4c,0xc2}; // -51 dB
  request.request={false,0x60,0,0x0502,4,quieter};
  if(submit(request,ticket)!=LinkAdmission::Accepted || !waitUntil([]{
      serviceTransport(nullptr,nullptr);return volumeWrites==1;
  },1000)){puts("FAIL Windows volume SET never reached UART");return 1;}
  request.request={false,0x10,0,0x0302,1,&muteOn};
  if(submit(request,ticket)!=LinkAdmission::Accepted || !waitUntil([]{
      serviceTransport(nullptr,nullptr);return source==1;
  },1000)){puts("FAIL Windows source SET never reached UART");return 1;}
  request.request={false,0x11,3,0x0202,0,nullptr};
  if(submit(request,ticket)!=LinkAdmission::Accepted || !waitUntil([]{
      serviceTransport(nullptr,nullptr);return preset==3;
  },1000)){puts("FAIL Windows preset LOAD never reached UART");return 1;}
  request.request={false,0x60,0,0x0503,4,quieter};
  if(submit(request,ticket)!=LinkAdmission::Invalid){puts("FAIL unrecognised volume interface admitted");return 1;}
  request.request={false,0x26,0,0x0d02,1,&muteOn};
  if(submit(request,ticket)!=LinkAdmission::Invalid){puts("FAIL remote Pico Wi-Fi write admitted");return 1;}
  request.request={false,0x30,0,0x0702,1,&muteOn};
  if(submit(request,ticket)!=LinkAdmission::Accepted || !waitUntil([]{
      serviceTransport(nullptr,nullptr);return loudness==1;
  },1000)) {puts("FAIL network effect write");return 1;}
  request.request={false,0x61,0,0x0500,1,&muteOn};
  if(submit(request,ticket)!=LinkAdmission::Accepted || !waitUntil([]{
      serviceTransport(nullptr,nullptr);return pagedMute==1;
  },1000)) {puts("FAIL bench mute write");return 1;}
  const uint32_t liveGeneration=transportStatus().generation;
  uint8_t bt[172]{},toggle=6;
  const auto btLocal=[&](const dspi_request_t &r){
    LinkAdmission a=LinkAdmission::Busy;
    waitUntil([&]{
      serviceTransport(nullptr,nullptr);
      a=executePagedLocal(r,liveGeneration,bt,sizeof(bt),local);
      return a!=LinkAdmission::Busy;
    },1000);
    return a==LinkAdmission::Accepted&&local.kind==DSPI_REPLY_ANSWERED&&local.status==0;
  };
  if(!btLocal({true,0x57,0,0x0d00,172,nullptr})||local.length!=172||bt[171]!=0x7f||
     !btLocal({false,0x56,0,0x0d00,1,&toggle})||btRemoteAction!=6){
    puts("FAIL Bluetooth metadata/control through the actual shared UART worker");
    return 1;
  }
  paged=false; // A replaced device must not receive a queued paged SET.
  if(submit(request,ticket)!=LinkAdmission::Accepted || !waitUntil([]{
      serviceTransport(nullptr,nullptr);
      return !transportStatus().pagedIdentityKnown;
  },3500) || invalidWrites) {puts("FAIL bench stale write on replacement");return 1;}
  requestStop();
  if(!waitUntil([]{return finishTransportStop();},2000))return 1;
  finalWire=true;paged=true;
  if(!beginTransport(uart,true)||!waitUntil([]{
       const auto s=transportStatus();return s.present&&s.pagedIdentityKnown&&s.pagedIdentity.wireLayout==42;
     },3500)){puts("FAIL final Link discovery");return 1;}
  const auto finalGeneration=transportStatus().generation;
  if(executePagedLocal({true,0x21,0,0x0200,16,nullptr},finalGeneration,bt,sizeof(bt),local)
         !=LinkAdmission::Accepted||local.length!=16||bt[8]!=0x40){
    puts("FAIL final Save State through UART worker");return 1;
  }
  request.request={true,0x10,11,0x0e02,24,nullptr};
  if(submit(request,ticket)!=LinkAdmission::Accepted){puts("FAIL final Channel Link Table read");return 1;}
  request.request={true,0x40,0,0x0202,5920,nullptr};
  if(submit(request,ticket)!=LinkAdmission::Invalid){puts("FAIL final accepted beta3 bulk length");return 1;}
  requestStop();
  if(!waitUntil([]{return finishTransportStop();},2000))return 1;
  puts("Actual Link worker: V38/V42, final Save State and native link reads, beta3 controls, and legacy reconnect PASS");
}
