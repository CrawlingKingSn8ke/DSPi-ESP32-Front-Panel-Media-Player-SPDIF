#include "DspiLinkTransport.h"
#include "DspiProtocolProfile.h"
#include "DspiPanelPagedAudio.h"
#include <Arduino.h>
#include <HardwareSerial.h>
#include <esp_heap_caps.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>

namespace DspiLink {
namespace {
struct Notice { uint32_t generation;uint16_t length;uint8_t bytes[132]; };
struct Result { dspi_reply_t wire{};uint32_t tag=0;bool ready=false;uint8_t bytes[8192]; };
struct State {
  Broker broker;
  dspi_link_t link{};
  uint8_t parser[DSPI_PARSER_BUFFER_BYTES(8192)];
  Result local,network;
  TransportStatus status;
  DspiProtocol::Profile pagedProfile{};
  DspiProtocol::CommandGate pagedGate{};
  HardwareSerial* serial=nullptr;
  SemaphoreHandle_t mutex=nullptr,localDone=nullptr;
  QueueHandle_t notices=nullptr;
  TaskHandle_t worker=nullptr;
  bool stopping=false;
  bool enablePagedLink=false;
  bool verifying=false;
  uint32_t localJob=0;
  uint32_t networkGenerations[2]{};
  bool abandonedLocal=false;
  bool localWanted=false;
  uint32_t localWindowUntil=0;
};
State* state=nullptr;
void lock(){xSemaphoreTake(state->mutex,portMAX_DELAY);}
void unlock(){xSemaphoreGive(state->mutex);}
bool portWrite(void*,const uint8_t* bytes,size_t size){
  if(state->serial->write(bytes,size)!=size)return false;
  state->serial->flush();return true;
}
size_t portRead(void*,uint8_t* bytes,size_t capacity,uint32_t timeout){
  const uint32_t start=millis();
  do {
    size_t count=0;
    while(count<capacity&&state->serial->available())bytes[count++]=uint8_t(state->serial->read());
    if(count)return count;
    if(!timeout)break;
    vTaskDelay(1);
  }while(uint32_t(millis()-start)<timeout);
  return 0;
}
bool portBaud(void*,uint32_t baud){state->serial->updateBaudRate(baud);return true;}
bool portRestart(void*){
  const uint32_t baud=dspi_link_baud(&state->link);
  state->serial->end();vTaskDelay(pdMS_TO_TICKS(20));
  state->serial->setRxBufferSize(4096);
  state->serial->begin(baud,SERIAL_8N1,16,17);return true;
}
uint32_t portTime(void*){return millis();}
void onNotice(void*,const uint8_t* packet,size_t size){
  Notice n{};
  lock();
  if(!state->status.present&&!state->status.pagedIdentityKnown){unlock();return;}
  if(size>sizeof(n.bytes)){++state->status.droppedNotifications;unlock();return;}
  n.generation=state->status.generation;
  unlock();
  n.length=uint16_t(size);memcpy(n.bytes,packet,size);
  if(xQueueSend(state->notices,&n,0)!=pdTRUE){lock();++state->status.droppedNotifications;unlock();}
}
void storeResult(Result& out,const dspi_reply_t& reply,uint32_t tag){
  out.wire=reply;out.tag=tag;
  if(reply.length>sizeof(out.bytes)){out.wire.kind=DSPI_REPLY_CORRUPT;out.wire.length=0;}
  if(out.wire.length)memcpy(out.bytes,reply.payload,out.wire.length);
  out.wire.payload=out.bytes;out.ready=true;
}
DspiProtocol::DiscoveryResult probeDevice(dspi_link_t &link,DspiProtocol::Profile& profile){
  DspiProtocol::CommandGate gate;
  return DspiProtocol::discover(gate,[&](const DspiProtocol::WireRequest &r,DspiProtocol::DiscoveryReply &out) {
    const dspi_request_t request={r.get,r.opcode,r.address,r.index,r.length,nullptr};
    const auto reply=dspi_link_transact(&link,&request,false);
    if(reply.kind!=DSPI_REPLY_ANSWERED||reply.length>sizeof(out.data))return false;
    out.status=reply.status;out.length=reply.length;
    if(reply.length)memcpy(out.data,reply.payload,reply.length);
    return true;
  },&profile,true);
}
bool readPagedExact(dspi_link_t &link,uint16_t id,uint8_t *out,uint16_t length){
  const dspi_request_t request={true,uint8_t(id),0,uint16_t(id&0xff00),length,nullptr};
  const auto reply=dspi_link_transact(&link,&request,false);
  if(reply.kind!=DSPI_REPLY_ANSWERED||reply.status||reply.length!=length||!reply.payload)return false;
  memcpy(out,reply.payload,length);
  return true;
}
bool readPagedIdentity(dspi_link_t& link,const DspiProtocol::Profile& profile,PagedIdentity& identity){
  if(!profile.paged())return false;
  PagedIdentity next{};
  next.wireLayout=profile.layout==DspiProtocol::Layout::V42?42:38;
  uint8_t serial[16],name[32],status[8],config[8];
  if(!readPagedExact(link,0x0121,serial,sizeof(serial))||
     !readPagedExact(link,0x0120,next.platform,sizeof(next.platform))||
     !readPagedExact(link,0x0b12,status,sizeof(status))||
     !readPagedExact(link,0x0b10,config,sizeof(config))||
     !readPagedExact(link,0x0124,name,sizeof(name)))return false;
  const auto p=next.platform;
  if(p[0]!=(profile.channels.inputs==8?1:0)||p[1]!=1||p[3]!=profile.channels.outputs||
     p[4]!=1||p[5]!=7||p[2]!=0x17||status[1]!=1||config[0]!=1||config[3]>1||
     (profile.layout==DspiProtocol::Layout::V42)!=(p[6]==0))return false;
  for(size_t i=0;i<sizeof(serial);++i){
    const uint8_t c=serial[i];
    if(!((c>='0'&&c<='9')||(c>='A'&&c<='F')||(c>='a'&&c<='f')))return false;
    next.serial[i]=char(c);
  }
  for(size_t i=0;i<sizeof(name)&&name[i];++i)
    next.board_name[i]=name[i]<0x20||name[i]==0x7f?' ':char(name[i]);
  next.notify_enabled=config[3]!=0;
  next.configured_baud=uint32_t(config[4])|uint32_t(config[5])<<8|
      uint32_t(config[6])<<16|uint32_t(config[7])<<24;
  identity=next;
  return true;
}
struct ProbeResult {
  bool legacy=false, paged=false;
  dspi_identity_t legacyIdentity{};
  PagedIdentity pagedIdentity{};
  DspiProtocol::Profile profile{};
};
ProbeResult verifyProbe(dspi_link_t &link,DspiProtocol::DiscoveryResult result,
                        const DspiProtocol::Profile& profile){
  ProbeResult found{};
  if(result==DspiProtocol::DiscoveryResult::Legacy)
    found.legacy=dspi_link_read_identity(&link,&found.legacyIdentity);
  else if(result==DspiProtocol::DiscoveryResult::PagedV38 || result==DspiProtocol::DiscoveryResult::PagedV42){
    found.paged=readPagedIdentity(link,profile,found.pagedIdentity);
    if(found.paged)found.profile=profile;
  }
  return found;
}
ProbeResult findDevice(dspi_link_t &link,bool scanBauds){
  static const uint32_t rates[]=DSPI_UART_BAUD_CANDIDATES;
  const auto first=dspi_link_baud(&link);
  DspiProtocol::Profile profile{};
  auto tryRate=[&](uint32_t rate){
    return dspi_link_set_baud(&link,rate)?probeDevice(link,profile):DspiProtocol::DiscoveryResult::NotReady;
  };
  auto result=scanBauds?tryRate(first):probeDevice(link,profile);
  if(scanBauds&&result==DspiProtocol::DiscoveryResult::NotReady)for(uint32_t rate:rates){
    if(rate==first)continue;
    result=tryRate(rate);
    if(result!=DspiProtocol::DiscoveryResult::NotReady)break;
  }
  if(scanBauds&&result==DspiProtocol::DiscoveryResult::NotReady)(void)dspi_link_set_baud(&link,first);
  return verifyProbe(link,result,profile);
}
void publishProbe(const ProbeResult& probe,bool previouslyPresent){
  // A verified paged identity grants only the explicitly allowed local core
  // commands. It is not an attachment or a network write grant.
  if(probe.paged && (!state->status.pagedIdentityKnown||
      strcmp(probe.pagedIdentity.serial,state->status.pagedIdentity.serial)||
      memcmp(probe.pagedIdentity.platform,state->status.pagedIdentity.platform,7)))
    ++state->status.generation;
  state->status.pagedIdentityKnown=probe.paged;
  state->status.pagedIdentity=probe.pagedIdentity;
  state->pagedProfile=probe.profile;
  state->pagedGate.invalidate();
  if(probe.paged){
    state->pagedGate.acceptProbe(DspiProtocol::Probe::Paged);
    state->pagedGate.acceptPagedProfile(probe.profile);
  }
  state->status.present=probe.legacy||(probe.paged&&state->enablePagedLink);
  if(probe.legacy){
    if(!previouslyPresent||memcmp(&probe.legacyIdentity,&state->status.identity,sizeof(dspi_identity_t)))
      ++state->status.generation;
    state->status.identity=probe.legacyIdentity;
  }else state->status.identity={};
  state->status.baud=dspi_link_baud(&state->link);
}
void worker(void*){
  dspi_port_t port={nullptr,portWrite,portRead,portBaud,portRestart,portTime};
  dspi_link_init(&state->link,&port,115200,state->parser,sizeof(state->parser),onNotice,nullptr);
  uint32_t nextProbe=0,nextIdentity=0;
  while(true){
    lock();const bool stop=state->stopping;
    // The completion buffer is not reused until its owner has copied it.
    const bool panelWindow=int32_t(state->localWindowUntil-millis())>0;
    const bool present=state->status.present;
    const bool paged=state->status.pagedIdentityKnown;
    const bool identityDue=(present||paged)&&int32_t(millis()-nextIdentity)>=0;
    auto* work=(!state->network.ready&&!state->local.ready&&!stop&&!identityDue)?state->broker.take(panelWindow):nullptr;
    const bool stale=work&&(!(work->pagedLocal?paged:
        (present&&paged==bool(work->request.index&0xff00)))||work->deviceGeneration!=state->status.generation||
        (work->owner==LinkOwner::Network&&work->session<2&&work->sessionGeneration!=state->networkGenerations[work->session]));
    const bool verifying=!work&&!stop&&(identityDue||(!present&&!paged&&int32_t(millis()-nextProbe)>=0));
    state->verifying=verifying;
    unlock();
    if(stop){
      dspi_link_listen(&state->link,20);
      lock();state->status.running=false;state->worker=nullptr;unlock();
      vTaskDelete(nullptr);return;
    }
    if(work){
      bool targetVerified=!stale;
      if(targetVerified&&paged&&!work->pagedLocal&&!work->request.is_get){
        uint8_t info[16]{},serial[16]{};
        targetVerified=readPagedExact(state->link,0x0110,info,sizeof(info))&&
          DspiProtocol::classifyProbe(0,info,sizeof(info))==DspiProtocol::Probe::Paged&&
          readPagedExact(state->link,0x0121,serial,sizeof(serial))&&
          memcmp(serial,state->status.pagedIdentity.serial,sizeof(serial))==0;
      }
      const dspi_reply_t reply=targetVerified?dspi_link_transact(&state->link,&work->request,work->mayRetry):
          dspi_reply_t{DSPI_REPLY_NO_DEVICE,0,nullptr,0,0};
      // Responses have no request ID. A failed operation cannot leave a
      // delayed same-shaped ACK waiting for the next user's request.
      if(!stale&&reply.kind!=DSPI_REPLY_ANSWERED)dspi_link_listen(&state->link,650);
      lock();
      if(work->owner==LinkOwner::Panel)storeResult(state->local,reply,0);
      else storeResult(state->network,reply,work->job);
      state->status.counters=*dspi_link_counters(&state->link);
      if(!stale&&(reply.kind!=DSPI_REPLY_ANSWERED||(!paged&&reply.status>=0x10))){
        state->status.present=false;
        state->status.pagedIdentityKnown=false;
        nextProbe=millis(); // re-probe before letting queued requests touch the device
      }
      state->broker.finish(work->ticket);state->status.busy=false;
      const bool local=work->owner==LinkOwner::Panel;
      if(!local&&state->localWanted){state->localWindowUntil=millis()+25;state->localWanted=false;}
      if(local)xSemaphoreGive(state->localDone);
      unlock();
    }else if(!present&&!paged&&verifying){
      const auto found=findDevice(state->link,true);
      lock();publishProbe(found,false);state->verifying=false;unlock();
      nextProbe=millis()+2000;nextIdentity=millis()+2000;
    }else if(verifying){
      // A working wire is not proof that the same DSPi/configuration remains.
      // Even a busy connection must periodically confirm that it still
      // reaches the same generation of firmware.
      const auto found=findDevice(state->link,false);
      lock();
      publishProbe(found,present);
      if(!found.legacy&&!found.paged)nextProbe=millis()+2000;
      state->verifying=false;unlock();nextIdentity=millis()+2000;
    }else{dspi_link_listen(&state->link,1);vTaskDelay(1);}
  }
}
}
bool beginTransport(HardwareSerial& serial,bool enablePagedLink){
  if(state){if(transportRunning())return true;if(!finishTransportStop())return false;}
  state=new(std::nothrow) State();if(!state)return false;
  state->enablePagedLink=enablePagedLink;
  state->mutex=xSemaphoreCreateMutex();state->localDone=xSemaphoreCreateBinary();
  state->notices=xQueueCreate(24,sizeof(Notice));state->serial=&serial;
  if(!state->mutex||!state->localDone||!state->notices){
    if(state->mutex)vSemaphoreDelete(state->mutex);if(state->localDone)vSemaphoreDelete(state->localDone);if(state->notices)vQueueDelete(state->notices);
    delete state;state=nullptr;return false;
  }
  serial.end();serial.setRxBufferSize(4096);serial.begin(115200,SERIAL_8N1,16,17);
  state->status.running=true;
  if(xTaskCreate(worker,"dspi-link-uart",4096,nullptr,2,&state->worker)!=pdPASS){
    vSemaphoreDelete(state->mutex);vSemaphoreDelete(state->localDone);vQueueDelete(state->notices);
    delete state;state=nullptr;return false;
  }
  return true;
}
bool transportRunning(){if(!state)return false;lock();bool run=state->status.running;unlock();return run;}
bool transportOwnsUart(){return state!=nullptr;}
bool finishTransportStop(){
  if(!state)return true;
  lock();const bool ready=state->stopping&&!state->status.running;unlock();
  if(!ready)return false;
  // Worker has performed its final UART drain and makes no further State or
  // serial accesses after publishing running=false under the mutex.
  auto* serial=state->serial;
  vQueueDelete(state->notices);vSemaphoreDelete(state->localDone);vSemaphoreDelete(state->mutex);
  delete state;state=nullptr;
  serial->end();serial->setRxBufferSize(256);serial->begin(115200,SERIAL_8N1,16,17);
  return true;
}
LinkAdmission submit(const TransportRequest& request,LinkTicket& ticket){
  if(!state)return LinkAdmission::Offline;
  const auto& r=request.request;
  const auto id=link_policy_command_id(r.request,r.index);
  const bool paged=id>=0x100;
  if(request.owner==LinkOwner::Panel || (paged&&!state->enablePagedLink))return LinkAdmission::Invalid;
  lock();
  if(state->stopping||!state->status.present){unlock();return LinkAdmission::Offline;}
  if(paged!=state->status.pagedIdentityKnown){unlock();return LinkAdmission::Invalid;}
  if(paged){
    const DspiProtocol::WireRequest wire{r.is_get,r.request,r.value,r.index,r.length};
    if(!DspiProtocol::bridgeLayoutAllows(state->pagedProfile,wire)){unlock();return LinkAdmission::Invalid;}
    bool allowed=false;
    if(r.is_get)
      allowed=link_policy_class(id,true)==LINK_CLASS_READ && id!=0x0241 && id!=0x0926 &&
         ((id!=0x0923&&id!=0x0924)||
           DspiProtocol::pagedLinkRuntimeAllowed(state->pagedProfile.channels,wire,nullptr));
    else if((id==0x0310||id==0x0211||id==0x0550||id==0x0560||id==0x0561)&&
            (r.payload||!r.length)&&r.length<=4&&((r.index&255)==0||(r.index&255)==2)){
      DspiProtocol::CoreWrite w{{false,r.request,r.value,uint16_t(r.index&0xff00),r.length},{}};
      if(r.length)memcpy(w.bytes,r.payload,r.length);
      allowed=link_policy_class(id,false)==LINK_CLASS_CONTROL&&DspiProtocol::coreWriteAllowed(state->pagedProfile,w);
    }else if(id==0x0e10)
      allowed=r.payload&&link_policy_class(id,false)==LINK_CLASS_CONTROL;
    else allowed=link_policy_class(id,false)==LINK_CLASS_CONTROL&&
      DspiProtocol::pagedLinkRuntimeAllowed(state->pagedProfile.channels,wire,r.payload);
    if(!allowed){unlock();return LinkAdmission::Invalid;}
  }
  auto input=request;input.deviceGeneration=state->status.generation;input.pagedLocal=false;
  const auto result=state->broker.submit(input,ticket);
  unlock();return result;
}
static LinkAdmission executeLocalImpl(const dspi_request_t& request,bool retry,bool paged,
    uint32_t expectedGeneration,uint8_t* bytes,uint16_t capacity,dspi_reply_t& reply){
  if(!state)return LinkAdmission::Offline;
  if(paged!=bool(request.index&0xff00))return LinkAdmission::Invalid;
  lock();
  if(state->stopping||!(paged?state->status.pagedIdentityKnown:
      (state->status.present&&!state->status.pagedIdentityKnown))||
     (paged&&expectedGeneration!=state->status.generation)){unlock();return LinkAdmission::Offline;}
  if(paged){
    const DspiProtocol::WireRequest r{request.is_get,request.request,request.value,request.index,request.length};
    bool allowed=false;
    if(r.get)allowed=(state->pagedGate.admits(r)||
      DspiProtocol::pagedPanelAudioAllowed(state->pagedProfile.channels,r,nullptr)||
      DspiProtocol::pagedHardwareReadAllowed(state->pagedProfile.channels,r)||
      DspiProtocol::pagedEffectAllowed(state->pagedProfile.channels,r,nullptr)||
      DspiProtocol::pagedRadioAllowed(r,nullptr)||
      DspiProtocol::pagedSpectrumAllowed(state->pagedProfile.channels,r,nullptr))&&bytes&&capacity>=r.length;
    else if((request.payload&&DspiProtocol::finalLinkEntryShape(state->pagedProfile,r))||
            DspiProtocol::pagedPresetWriteAllowed(r,request.payload)||
            DspiProtocol::pagedSourceNameWriteAllowed(r,request.payload)||
            DspiProtocol::pagedPanelAudioAllowed(state->pagedProfile.channels,r,request.payload)||
            DspiProtocol::pagedEffectAllowed(state->pagedProfile.channels,r,request.payload)||
            DspiProtocol::pagedRadioAllowed(r,request.payload)||
            DspiProtocol::pagedSpectrumAllowed(state->pagedProfile.channels,r,request.payload))allowed=true;
    else if((request.payload||!r.length)&&r.length<=4){
      DspiProtocol::CoreWrite w{r,{}};
      if(r.length)memcpy(w.bytes,request.payload,r.length);
      allowed=DspiProtocol::coreWriteAllowed(state->pagedProfile,w);
    }
    if(!allowed){unlock();return LinkAdmission::Invalid;}
  }
  if(state->verifying||state->broker.active()||state->network.ready||state->local.ready||state->abandonedLocal){
    state->localWanted=true;
    if(state->network.ready)state->localWindowUntil=millis()+25;
    unlock();return LinkAdmission::Busy;
  }
  TransportRequest input{};input.request=request;input.owner=LinkOwner::Panel;input.mayRetry=retry;input.job=state->localJob;
  input.pagedLocal=paged;
  input.deviceGeneration=state->status.generation;
  LinkTicket ticket;auto result=state->broker.submit(input,ticket);
  if(result==LinkAdmission::Accepted){state->localWanted=false;state->localWindowUntil=0;}
  unlock();
  if(result!=LinkAdmission::Accepted)return result;
  // No caller stack pointer is queued. If the short V38 deadline expires,
  // cancel an unsent operation or let the worker quarantine an active one.
  if(xSemaphoreTake(state->localDone,pdMS_TO_TICKS(paged?300:2300))!=pdTRUE){
    lock();
    if(state->local.ready){
      state->local.ready=false;
      xSemaphoreTake(state->localDone,0);
    }else state->abandonedLocal=state->broker.abandon(ticket);
    unlock();
    reply={DSPI_REPLY_TIMEOUT,0,nullptr,0,1};return LinkAdmission::Accepted;
  }
  lock();reply=state->local.wire;
  if(reply.length>capacity){reply.kind=DSPI_REPLY_CORRUPT;reply.length=0;}
  if(reply.length)memcpy(bytes,state->local.bytes,reply.length);
  reply.payload=bytes;state->local.ready=false;unlock();return result;
}
LinkAdmission executeLocal(const dspi_request_t& r,bool retry,uint8_t* bytes,uint16_t cap,dspi_reply_t& reply){
  return executeLocalImpl(r,retry,false,0,bytes,cap,reply);
}
LinkAdmission executePagedLocal(const dspi_request_t& r,uint32_t gen,uint8_t* bytes,uint16_t cap,dspi_reply_t& reply){
  return executeLocalImpl(r,false,true,gen,bytes,cap,reply);
}
void serviceTransport(NotificationHandler notification,ReplyHandler remote){
  if(!state)return;
  lock();if(state->abandonedLocal&&state->local.ready){state->local.ready=false;state->abandonedLocal=false;xSemaphoreTake(state->localDone,0);}unlock();
  for(unsigned i=0;i<24;++i){
    Notice n{};
    lock();
    const bool received=!state->verifying&&xQueueReceive(state->notices,&n,0)==pdTRUE;
    const bool current=received&&(state->status.present||state->status.pagedIdentityKnown)&&
        n.generation==state->status.generation;
    unlock();
    if(!received)break;
    if(current&&notification)notification(n.bytes,n.length);
  }
  // Only the main loop calls this; the worker cannot reuse bytes until ready
  // is cleared, after the synchronous consumer has copied them.
  lock();const bool ready=state->network.ready;auto reply=state->network.wire;uint32_t tag=state->network.tag;unlock();
  if(ready){if(remote)remote(tag,reply);lock();state->network.ready=false;unlock();}
}
TransportStatus transportStatus(){if(!state)return {};lock();auto s=state->status;s.busy=state->broker.busy();unlock();return s;}
void localJob(uint32_t job){if(!state)return;lock();state->localJob=job;state->broker.setLocalJob(job);unlock();}
void networkSession(uint16_t slot,uint32_t generation){if(!state||slot>=2)return;lock();state->networkGenerations[slot]=generation;unlock();}
void requestStop(){if(!state)return;lock();state->stopping=true;unlock();}
bool stopped(){return !state||!transportRunning();}
}
