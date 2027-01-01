#pragma once
#include "PanelControls.h"
extern "C" {
#include "src/dspi_link_vendor/dspi_frame.h"
}

namespace DspiProtocol {
enum class Probe : uint8_t { NotReady, LegacyCandidate, Paged, Unsupported };
enum class Layout : uint8_t { Unknown, V38, V42 };

// Only call for a CRC-checked GET reply associated with the discovery request.
// LegacyCandidate is not permission to write; legacy identity still needs validation.
inline Probe classifyProbe(uint8_t status, const uint8_t *data, size_t len) {
  if (status == 2 && len == 0) return Probe::LegacyCandidate;
  if (status || len != 16 || !data || memcmp(data, "DSPi", 4)) return Probe::NotReady;
  if (data[4] != 1) return Probe::Unsupported;
  if (!data[6]) return Probe::NotReady;
  return Probe::Paged;
}

struct Profile {
  Layout layout = Layout::Unknown;
  PanelControls::ChannelMap channels{};
  bool paged() const {return layout==Layout::V38||layout==Layout::V42;}
  uint16_t bulkBytes() const {return layout==Layout::V38?5920:layout==Layout::V42?5692:0;}
  uint8_t directoryBytes() const {return layout==Layout::V38?7:layout==Layout::V42?5:0;}
  uint8_t lastSource() const {return layout==Layout::V42?9:7;}
  uint8_t meterBytes() const {
    return layout == Layout::Unknown ? 0 : uint8_t(2 * (channels.inputs + channels.outputs) + 7);
  }
};

// Compare independent SYS.PLATFORM and STORE.ALL_PARAMS header evidence.
// This identifies topology, not individual command capabilities or transport rights.
inline Profile identifyPagedProfile(const uint8_t *platform, size_t platformLen,
                                    const uint8_t *header, size_t headerLen) {
  if (!platform || platformLen != 7 || !header || headerLen < 16) return {};
  const uint8_t chip = platform[0];
  const Layout layout=header[0]==38?Layout::V38:header[0]==42?Layout::V42:Layout::Unknown;
  Profile result{layout,{}};
  if (!result.paged() || chip > 1 || header[1] != chip || header[5] != 12 ||
      (uint16_t(header[6]) | uint16_t(header[7]) << 8) != result.bulkBytes()) return {};
  const bool final117=platform[1]==1&&platform[4]==1&&platform[5]==7&&platform[6]==0;
  if((layout==Layout::V42)!=final117)return {};
  const uint8_t inputs = chip ? 8 : 2;
  const uint8_t outputs = chip ? 8 : 4;
  if (platform[3] != outputs || header[2] != inputs + outputs ||
      header[3] != outputs || header[4] != inputs) return {};
  // Capability checks must turn on write access separately.
  result.channels = {inputs, outputs, uint8_t(outputs / 2), false};
  return result;
}

inline Profile beta3Profile(const uint8_t *platform, size_t platformLen,
                            const uint8_t *header, size_t headerLen) {
  const auto profile=identifyPagedProfile(platform,platformLen,header,headerLen);
  return profile.layout==Layout::V38?profile:Profile{};
}

struct WireRequest {
  bool get;
  uint8_t opcode;
  uint16_t address, index, length;
};

inline bool finalLinkEntryShape(const Profile &profile,const WireRequest &r){
  return profile.layout==Layout::V42&&r.index==0x0e00&&r.opcode==0x10&&r.address<12&&r.length==24;
}

// Revision-dependent constraints. Call in addition to (not instead of) the
// Link role policy, request ownership checks, and command-specific validators.
inline bool bridgeLayoutAllows(const Profile &profile,const WireRequest &r) {
  if(!profile.paged() || ((r.index&0xff)!=0&&(r.index&0xff)!=2))return false;
  const auto id=uint16_t((r.index&0xff00)|r.opcode);
  if(id==0x0240)return !r.address&&(r.get?r.length<=profile.bulkBytes():r.length==profile.bulkBytes());
  if(profile.layout!=Layout::V42)
    return id!=0x0217&&id!=0x0218&&id!=0x0313&&id!=0x0d49&&
        id!=0x0d58&&id!=0x0d59&&id!=0x0d5a&&id!=0x0d5b&&
        !(r.get&&id==0x0221)&&(id<0x0e00||id>=0xf000);
  switch(id){
    case 0x0215:return r.get&&!r.address&&r.length==5;
    case 0x0217:return r.get&&!r.address&&r.length==2;
    case 0x0218:return r.get&&!r.address&&r.length==1;
    case 0x0220:return r.get&&!r.address&&r.length==2;
    case 0x0221:return r.get&&!r.address&&r.length==16;
    case 0x0230:case 0x0552:case 0x0553:case 0x0d43:case 0x0d55:return false;
    case 0x0313:return r.get&&!r.address&&r.length==4;
    case 0x0551:return r.get&&!r.address&&r.length==5;
    case 0x0a10:return r.get&&!r.address&&r.length==51;
    case 0x0a13:return r.get&&!r.address&&r.length==12;
    case 0x0d44:return r.get&&!r.address&&r.length==156;
    case 0x0d49:return r.get&&!r.address&&r.length==16;
    case 0x0d59:case 0x0d5a:return r.get&&!r.address&&r.length==4;
    case 0x0e10:return r.address<12&&r.length==24;
    case 0x0e11:case 0x0e20:case 0x0e21:return false;
    default:return id<0x0e00;
  }
}

inline constexpr uint16_t CoreIds[] = {0x0121,0x0140,0x0310,0x0550,0x0560,0x0561,0x0214,0x0312,0x0910};
inline constexpr uint8_t CoreLengths[] = {16,16,1,4,4,1,1,32,0};
inline uint8_t coreLength(size_t step, uint8_t meterBytes) {
  return CoreLengths[step] ? CoreLengths[step] : meterBytes;
}

struct SerialRequestFrame {
  uint8_t header[DSPI_FRAME_REQUEST_HEADER_BYTES];
  uint8_t crc[DSPI_FRAME_CRC_BYTES];
};

inline SerialRequestFrame encodeSerialRequest(const WireRequest &r, const uint8_t *payload) {
  const dspi_request_t native{r.get, r.opcode, r.address, r.index, r.length, payload};
  SerialRequestFrame frame{};
  dspi_frame_encode_request(&native, frame.header, frame.crc);
  return frame;
}

// Admission for protocol selection only. Capability, role, payload and
// transaction ownership checks remain the caller's responsibility.
class CommandGate {
 public:
  void invalidate() { state_ = State::Unknown; }
  void acceptProbe(Probe probe) {
    switch (probe) {
      case Probe::LegacyCandidate: state_ = State::LegacyPending; break;
      case Probe::Paged: state_ = State::PagedPending; break;
      case Probe::Unsupported: state_ = State::Unsupported; break;
      default: invalidate(); break;
    }
  }

  bool acceptLegacyPlatform(const uint8_t *data, size_t len) {
    if (state_ != State::LegacyPending || !data || (len != 4 && len != 7) ||
        data[0] > 1 || data[1] != 1 || data[2] == 0 || data[2] > 0x16 ||
        data[3] != (data[0] ? 9 : 5)) return false;
    if (len == 7 && (data[4] > 1 || data[5] > 15 ||
        data[2] != ((data[4] << 4) | data[5]))) return false;
    state_ = State::Legacy;
    return true;
  }

  bool acceptPagedProfile(const Profile &profile) {
    if (state_ != State::PagedPending || !profile.paged() ||
        !((profile.channels.inputs == 8 && profile.channels.outputs == 8) ||
          (profile.channels.inputs == 2 && profile.channels.outputs == 4))) return false;
    meterBytes_ = profile.meterBytes();
    outputCount_ = profile.channels.outputs;
    layout_ = profile.layout;
    state_ = State::PagedReadOnly;
    return true;
  }

  bool admits(const WireRequest &request) const {
    const uint8_t iface = uint8_t(request.index);
    if (iface != 0 && iface != 2) return false;
    const auto id = uint16_t((request.index & 0xff00) | request.opcode);
    if (id == 0x0110)
      return request.get && request.address == 0 && request.length == 16;
    switch (state_) {
      case State::LegacyPending:
        return id == 0x007f && request.get && request.address == 0 && request.length == 7;
      case State::PagedPending:
        return request.get && request.address == 0 &&
          ((id == 0x0120 && request.length == 7) ||
           (id == 0x0240 && request.length == 16));
      case State::Legacy: return id < 0x0100;
      case State::PagedReadOnly:
        if (!request.get || iface != 0) return false;
        if (layout_==Layout::V42 && id==0x0e10)return request.address<12&&request.length==24;
        if (layout_==Layout::V42 && id==0x0520)return request.address<outputCount_&&request.length==1;
        if (id == 0x0312) return request.address<=(layout_==Layout::V42?9:7) && request.length==32;
        if (id == 0x0213) return request.address<10 && request.length==32;
        if (request.address) return false;
        if (id == 0x0215) return request.length==(layout_==Layout::V42?5:7);
        if (layout_==Layout::V42) {
          if (id == 0x0218) return request.length==1;
          if (id == 0x0221) return request.length==16;
          if (id == 0x0313) return request.length==4;
          if (id == 0x0d49) return request.length==16;
        }
        if (id == 0x0320 || id == 0x0328) return request.length == 16;
        if (id == 0x0324) return request.length == 7;
        if (id == 0x0334 || id == 0x0340) return request.length == 1;
        if (id == 0x0d55) return layout_==Layout::V38 && request.length==4;
        if (id == 0x0551) return layout_==Layout::V38 && request.length==1;
        if (id == 0x0553) return layout_==Layout::V38 && request.length==4;
        for (size_t i = 0; i < sizeof(CoreLengths); ++i)
          if (id == CoreIds[i]) return request.length == coreLength(i, meterBytes_);
        return false;
      default: return false;
    }
  }
 private:
  enum class State : uint8_t { Unknown, LegacyPending, Legacy, PagedPending, PagedReadOnly, Unsupported };
  State state_ = State::Unknown;
  uint8_t meterBytes_ = 0;
  uint8_t outputCount_ = 0;
  Layout layout_ = Layout::Unknown;
};

enum class DiscoveryResult : uint8_t { NotReady, Legacy, PagedV38, PagedV42, Unsupported };
struct DiscoveryReply {
  uint8_t status = 0;
  uint16_t length = 0;
  uint8_t data[16]{};
};

// Exchange must consume a complete, matched, CRC-valid GET reply and copy at
// most 16 payload bytes. Initiating discovery revokes the previous mode.
// A caller must opt into V42 after its transport and write rules are ready.
template<class Exchange>
DiscoveryResult discover(CommandGate &gate, Exchange exchange, Profile *identified = nullptr,
                         bool allowFinal = false) {
  if (identified) *identified = {};
  gate.invalidate();
  DiscoveryReply reply{};
  if (!exchange({true, 0x10, 0, 0x0100, 16}, reply)) return DiscoveryResult::NotReady;
  const auto probe = classifyProbe(reply.status, reply.data, reply.length);
  gate.acceptProbe(probe);
  if (probe == Probe::LegacyCandidate) {
    reply = {};
    if (exchange({true, 0x7f, 0, 2, 7}, reply) && !reply.status &&
        gate.acceptLegacyPlatform(reply.data, reply.length)) return DiscoveryResult::Legacy;
  } else if (probe == Probe::Paged) {
    DiscoveryReply platform{};
    reply = {};
    if (exchange({true, 0x20, 0, 0x0100, 7}, platform) && !platform.status && platform.length == 7 &&
        exchange({true, 0x40, 0, 0x0200, 16}, reply) && !reply.status && reply.length == 16) {
      const auto profile = identifyPagedProfile(platform.data, platform.length, reply.data, reply.length);
      if(profile.layout==Layout::V42&&!allowFinal){
        gate.invalidate();
        return DiscoveryResult::Unsupported;
      }
      if (gate.acceptPagedProfile(profile)) {
        if (identified) *identified = profile;
        return profile.layout==Layout::V42?DiscoveryResult::PagedV42:DiscoveryResult::PagedV38;
      }
    }
  }
  gate.invalidate();
  return probe == Probe::Unsupported ? DiscoveryResult::Unsupported : DiscoveryResult::NotReady;
}

struct CoreStatus {
  bool valid = false, userMute = false;
  char serial[17]{};
  char sourceName[33]{};
  uint8_t source = 0, cpu0 = 0, cpu1 = 0, activeInputs = 0, activePreset = 0xff;
  uint32_t rate = 0, clipFlags = 0;
  float userDb = 0, masterDb = 0;
  uint16_t peaks[16]{}; // Inputs, then outputs, using the identified topology.
};

inline bool isPagedSpdifSource(uint8_t source) {
  return source == 1 || (source >= 4 && source <= 6);
}

struct PresetDirectory {
  bool valid=false;
  uint16_t mask=0;
  uint8_t active=0xff;
  char names[10][33]{};
  bool occupied(uint8_t slot) const {return valid && slot<10 && (mask&(1u<<slot));}
};

inline bool pagedPresetWriteAllowed(const WireRequest& r,const uint8_t* data) {
  if(r.get||r.index!=0x0200||r.address>=10)return false;
  if(r.opcode==0x10||r.opcode==0x11)return !r.length;
  if(r.opcode!=0x13||!data||r.length<2||r.length>32||data[r.length-1])return false;
  for(size_t n=0;n+1<r.length;++n)if(data[n]<32||data[n]==127)return false;
  return PanelControls::validStoredName(reinterpret_cast<const char*>(data),r.length-1);
}
inline bool pagedSourceNameWriteAllowed(const WireRequest& r,const uint8_t* data){
  if(r.get||r.index!=0x0300||r.opcode!=0x12||r.address>=8||!data||
     !r.length||r.length>32||data[r.length-1])return false;
  for(size_t n=0;n+1<r.length;++n)if(data[n]<32||data[n]>126)return false;
  return true;
}
enum class PresetSaveEvidence:uint8_t { Unconfirmed, Accepted, Observed };
inline PresetSaveEvidence pagedPresetSaveEvidence(uint8_t slot,uint8_t activeBefore,
    uint16_t before,uint8_t activeAfter,uint16_t after){
  if(slot>=10||activeAfter!=slot||!(after&(1u<<slot)))return PresetSaveEvidence::Unconfirmed;
  return activeBefore!=slot||!(before&(1u<<slot))?PresetSaveEvidence::Observed:PresetSaveEvidence::Accepted;
}

// Address each name by slot. Recheck the directory before showing the list
// so a save/delete by Console cannot pair unrelated names with a new mask.
class PresetDirectorySweep {
 public:
  void reset(const Profile &profile) {
    resetSweep();
    directoryLength_=profile.layout==Layout::V42?5:7;
  }
  WireRequest request() const {
    return slot_<10 ? WireRequest{true,0x13,slot_,0x0200,32}
                    : WireRequest{true,0x15,0,0x0200,directoryLength_};
  }
  bool accept(const uint8_t* bytes,size_t n,PresetDirectory& out) {
    if(!bytes || n!=request().length) return false;
    if(slot_<10) {
      for(size_t i=0;i<n&&bytes[i];++i)
        pending_.names[slot_][i]=bytes[i]<32||bytes[i]==127?' ':char(bytes[i]);
      nextSlot(slot_+1);
      return true;
    }
    if(checking_) {
      if(memcmp(header_,bytes,directoryLength_)){resetSweep();return false;}
      pending_.valid=true;
      out=pending_;
      resetSweep();
      return true;
    }
    const uint16_t mask=uint16_t(bytes[0]|uint16_t(bytes[1])<<8);
    if((mask&~0x03ffu) || (bytes[4]>=10 && bytes[4]!=0xff))return false;
    memcpy(header_,bytes,directoryLength_);
    pending_.mask=mask;
    pending_.active=bytes[4];
    checking_=true;
    nextSlot(0);
    return true;
  }
 private:
  void resetSweep(){slot_=10;checking_=false;pending_={};}
  void nextSlot(uint8_t slot){while(slot<10&&!(pending_.mask&(1u<<slot)))++slot;slot_=slot;}
  uint8_t slot_=10,header_[7]{};
  uint8_t directoryLength_=7;
  bool checking_=false;
  PresetDirectory pending_{};
};

enum class PagedNotice : uint8_t { Ignore, Refresh, Reload };
enum : uint8_t {
  FeedbackMute=1, FeedbackMaster=2, FeedbackUser=4, FeedbackSweep=8, FeedbackReload=16,
  FeedbackPreset=32, FeedbackSource=64
};
inline uint8_t pagedWriteFeedback(uint16_t id) {
  switch (id) {
    case 0x0550: return FeedbackMaster;
    case 0x0560: return FeedbackUser;
    case 0x0561: return FeedbackMute;
    case 0x0310: return FeedbackSource;
    case 0x0312: return FeedbackSweep;
    case 0x0211: return FeedbackReload|FeedbackPreset;
    case 0x0210: case 0x0212: case 0x0213: case 0x0230: case 0x0240:
      return FeedbackReload;
    default: return 0;
  }
}
inline uint8_t pagedReplyFeedback(uint16_t id,bool write,bool answered,uint8_t status,
                                  uint32_t submitted,uint32_t current) {
  if(!write || submitted!=current || (answered && status)) return 0;
  return pagedWriteFeedback(id);
}
inline PagedNotice pagedNoticeAction(const uint8_t *data,size_t length) {
  if(!data || length<4 || data[0]!=2) return PagedNotice::Ignore;
  switch(data[1]){
    case 2: {
      if(length<12) return PagedNotice::Ignore;
      const uint16_t offset=uint16_t(data[4]|uint16_t(data[5])<<8);
      const uint16_t count=uint16_t(data[6]|uint16_t(data[7])<<8);
      return count && length==size_t(12)+count && uint32_t(offset)+count<=5920
        ? PagedNotice::Refresh : PagedNotice::Ignore;
    }
    case 3: case 4:
      return length==8 ? PagedNotice::Reload : PagedNotice::Ignore;
    case 5: case 8: case 0x0e: case 0x11:
      return length==8 ? PagedNotice::Refresh : PagedNotice::Ignore;
    case 9:
      return length==9 ? PagedNotice::Refresh : PagedNotice::Ignore;
    case 0x0b:
      return length==10 ? PagedNotice::Refresh : PagedNotice::Ignore;
    case 0x0f: case 0x10:
      return length==40 && data[4]<=(data[1]==0x10 ? 0 : 7)
        ? PagedNotice::Refresh : PagedNotice::Ignore;
    default: return PagedNotice::Ignore;
  }
}

inline uint8_t pagedNoticeFeedback(const uint8_t *data,size_t length) {
  if(pagedNoticeAction(data,length)!=PagedNotice::Refresh || data[1]!=2) return 0;
  const uint16_t start=uint16_t(data[4]|uint16_t(data[5])<<8);
  const uint32_t end=uint32_t(start)+(data[6]|uint16_t(data[7])<<8);
  // V38 offsets identify what to read back; notification bytes are not
  // assigned to the live state. A span may cover more than one field.
  return uint8_t((start<4408 && end>4404 ? FeedbackMaster : 0) |
                 (start<=4420 && end>4420 ? FeedbackSource : 0) |
                 (start<4456 && end>4452 ? FeedbackUser : 0) |
                 (start<4457 && end>4456 ? FeedbackMute : 0));
}

class PagedFeedbackQueue {
 public:
  void add(uint8_t fields,uint32_t generation,uint32_t now) {
    if(!fields) return;
    ++revision_;
    if(!pending_ || generation!=generation_ || expired(now)){
      pending_=0; generation_=generation; until_=now+750;
    }
    pending_|=fields;
  }
  uint8_t next(uint32_t generation,uint32_t now) const {
    return valid(generation,now)?uint8_t(pending_ & (0u-pending_)):0;
  }
  uint8_t take(uint32_t generation,uint32_t now) {
    const uint8_t result=valid(generation,now)?pending_:0;
    pending_=0;
    return result;
  }
  void clear(uint8_t fields=0xff) {pending_ &= uint8_t(~fields);}
  uint32_t revision() const {return revision_;}
  void confirm(uint8_t fields,uint32_t before) {if(revision_==before)clear(fields);}
 private:
  bool expired(uint32_t now)const{return int32_t(now-until_)>=0;}
  bool valid(uint32_t generation,uint32_t now)const{return generation==generation_&&!expired(now);}
  uint32_t generation_=0,until_=0,revision_=0;
  uint8_t pending_=0;
};

struct CoreOutputPair { uint16_t left, right; bool clipping; };
inline CoreOutputPair meterTapPair(const uint16_t *peaks,uint8_t count,uint8_t inputSlots,
                                  uint8_t activeInputs,uint32_t clip,bool input){
  if(!peaks||!inputSlots||inputSlots>8||count<inputSlots)return {};
  const uint8_t start=input?0:inputSlots;
  const uint8_t live=input?(activeInputs<inputSlots?activeInputs:inputSlots):count-start;
  if(!live)return {};
  const bool stereo=live>1;
  return {peaks[start],uint16_t(stereo?peaks[start+1]:0),
      (clip & ((stereo?3u:1u)<<start))!=0};
}
inline CoreOutputPair coreOutputPair(const Profile &profile, const CoreStatus &s) {
  const auto i = profile.channels.inputs;
  if (!s.valid || (i != 2 && i != 8)) return {};
  return {s.peaks[i], s.peaks[i+1], (s.clipFlags & (uint32_t(3) << i)) != 0};
}

inline uint8_t coreSpdifSourceMask(const uint8_t *p, size_t n) {
  if (!p || n!=7 || p[0]!=4 || p[1]!=1 || p[2]<1 || p[2]>p[0]) return 0;
  return uint8_t(2 | (((1u << (p[2]-1)) - 1u) << 4));
}

inline bool coreMediaPinMatches(const uint8_t *p,size_t n,uint8_t expected) {
  return (coreSpdifSourceMask(p,n)&2) && p[3]==expected;
}

inline bool coreMediaLocked(const uint8_t *p,size_t n,uint32_t hz) {
  return p && n==16 && p[0]==2 && p[1]==1 &&
      (uint32_t(p[4]) | uint32_t(p[5])<<8 | uint32_t(p[6])<<16 | uint32_t(p[7])<<24)==hz;
}

inline bool coreRestoreMediaSource(const char *captured,const char *live,uint8_t source,
                                   bool owns,uint8_t expected=1) {
  return owns && source==expected && expected<=1 && captured && *captured && live && !strcmp(captured,live);
}

struct SourceOptions {uint16_t valid=0,selectable=0;};
inline bool decodeFinalSourceOptions(const uint8_t *data,size_t n,SourceOptions &out) {
  if(!data||n!=4)return false;
  const uint16_t valid=uint16_t(data[0]|uint16_t(data[1])<<8);
  const uint16_t selectable=uint16_t(data[2]|uint16_t(data[3])<<8);
  if((valid&~0x03ffu)||(selectable&~valid)||!(selectable&1u))return false;
  out={valid,selectable};return true;
}
inline uint8_t coreNextSource(uint8_t current,int direction,uint16_t available,uint8_t last=7) {
  if(current>last || last>9 || !direction) return current;
  const unsigned count=last+1;
  for(unsigned n=1;n<=count;++n) {
    const uint8_t candidate=(current+(direction>0?n:count-n))%count;
    if(available & (1u<<candidate)) return candidate;
  }
  return current;
}

struct CoreWrite {
  WireRequest request;
  uint8_t bytes[4];
};

inline CoreWrite coreByteWrite(uint16_t id, uint8_t v) {
  return {{false,uint8_t(id),0,uint16_t(id & 0xff00),1},{v,0,0,0}};
}

inline bool makeCoreVolumeWrite(bool master, float db, CoreWrite &out) {
  if (!(db <= 0 && db >= (master ? -128.0f : -60.0f))) return false;
  if (db == 0) db = 0; // Canonicalise negative zero.
  uint32_t bits;
  memcpy(&bits,&db,4);
  out = {{false,uint8_t(master ? 0x50 : 0x60),0,0x0500,4},
         {uint8_t(bits),uint8_t(bits>>8),uint8_t(bits>>16),uint8_t(bits>>24)}};
  return true;
}

inline float coreVolumeReply(const uint8_t *bytes) {
  const uint32_t bits = uint32_t(bytes[0]) | uint32_t(bytes[1])<<8 |
      uint32_t(bytes[2])<<16 | uint32_t(bytes[3])<<24;
  float db;
  memcpy(&db,&bits,4);
  return db;
}

inline bool coreWriteAllowed(const Profile &profile, const CoreWrite &w) {
  const auto &r=w.request;
  if (!profile.paged() || r.get || (r.index & 0xff)) return false;
  const auto id=r.index|r.opcode;
  if (id==0x0211) return r.address<10 && r.length==0;
  if (r.address) return false;
  // Master Volume Save is a zero-payload action, separate from the live SET.
  if (id==0x0552) return profile.layout==Layout::V38 && r.length==0;
  // V42 explicit save is called only by the front panel's guarded direct-UART editor.
  if (id==0x0222) return profile.layout==Layout::V42 && r.length==0;
  if (id==0x0310) return r.length==1 && w.bytes[0]<=profile.lastSource() &&
      (w.bytes[0]!=3 || profile.channels.inputs==8);
  if (id==0x0561) return r.length==1 && w.bytes[0]<=1;
  if (id==0x0551) return profile.layout==Layout::V38 && r.length==1 && w.bytes[0]<=1;
  if ((id!=0x0550 && id!=0x0560) || r.length!=4) return false;
  CoreWrite checked{};
  return makeCoreVolumeWrite(id==0x0550,coreVolumeReply(w.bytes),checked);
}

template<class Master,class Mute,class Send,class Confirm,class ReadMaster,class Verify>
bool guardedPresetLoad(uint8_t slot,float originalMaster,bool originalMute,bool perPreset,
                       Master master,Mute mute,Send send,Confirm confirm,ReadMaster readMaster,Verify verify) {
  if(slot>=10 || !(originalMaster>=-128.0f && originalMaster<=0))return false;
  const float guard=originalMaster < -60.0f ? originalMaster : -60.0f;
  if(!master(guard)||!mute(true))return false;
  if(!send(slot)||!confirm(slot))return false;
  float target=originalMaster;
  if(perPreset){
    if(!mute(true)||!readMaster(target)||!(target>=-128 && target<=0))return false;
    if(!master(target<guard?target:guard))return false;
  } else if(!master(guard)||!mute(true))return false;
  return verify()&&master(target)&&mute(originalMute);
}

// Final autosaves device settings. Never stage a temporary master gain as
// the guard: it could be saved while Console has configured save on silence.
// Call only for an occupied slot, and restore mute only after verified load.
template<class Mute,class Send,class Confirm,class ReadDestination>
bool guardedFinalPresetLoad(uint8_t slot,float originalMaster,bool originalMute,
                            Mute mute,Send send,Confirm confirm,ReadDestination readDestination) {
  if(slot>=10 || !(originalMaster>=-128.0f&&originalMaster<=0))return false;
  if(!mute(true)||!send(slot)||!confirm(slot)||!mute(true))return false;
  uint8_t recall=0xff;float master=1;
  if(!readDestination(recall,master)||(recall&~0x0fu)||!(master>=-128.0f&&master<=0))return false;
  if(!(recall&4) && !(master-originalMaster>=-0.008f&&master-originalMaster<=0.008f))
    return false;
  if(originalMute)return true;
  if(mute(false))return true;
  mute(true);
  return false;
}

// Pico clip flags are sticky. A local two-second indication must not clear
// flags belonging to another client, nor re-arm from the same sticky bit.
class ClipHold {
public:
  void observe(uint32_t mask,uint32_t now) {
    const uint16_t edges=uint16_t(mask)&~seen_;
    seen_=uint16_t(mask);
    valid_=active(now)|edges;
    for(unsigned i=0;i<16;++i)if(edges&(1u<<i))at_[i]=now;
  }
  uint16_t active(uint32_t now) const {
    uint16_t active=valid_;
    for(unsigned i=0;i<16;++i)
      if((active&(1u<<i))&&uint32_t(now-at_[i])>=2000)active&=~(1u<<i);
    return active;
  }
private:
  uint32_t at_[16]{};
  uint16_t seen_=0,valid_=0;
};

inline bool coreWriteMatches(const CoreWrite &w, const uint8_t *data, size_t n) {
  if (!data || n!=w.request.length || (n!=1 && n!=4)) return false;
  if (n==1) return data[0]==w.bytes[0];
  const float delta=coreVolumeReply(data)-coreVolumeReply(w.bytes);
  return delta>=-0.008f && delta<=0.008f; // User volume is quantised to 1/256 dB.
}

template<class Set,class Read>
bool verifyCoreWrite(const Profile &p, const CoreWrite &w, unsigned attempts, Set set, Read read) {
  if (!attempts || !coreWriteAllowed(p,w) || !set(w)) return false;
  WireRequest r=w.request;
  r.get=true;
  for (unsigned i=0;i<attempts;++i) {
    uint8_t response[4]{};
    if (read(r,response) && coreWriteMatches(w,response,r.length)) return true;
  }
  return false; // At no point is a SET replayed.
}

enum class MasterLimitResult : uint8_t { Saved, Unavailable, MuteUnconfirmed, SaveUnconfirmed, RestoreFailed,
                                         Applied, Pending, WaitingForSilence, AutosaveFailed };
inline uint32_t saveStatusWord(const uint8_t *p){
  return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;
}
inline MasterLimitResult finalLimitSaveState(const uint8_t *p,size_t n,uint32_t savesBefore,
                                           bool observedMasterPending=false) {
  if(!p||n!=16)return MasterLimitResult::Applied;
  const bool masterPending=(saveStatusWord(p+8)&(1u<<6))!=0; // REC_MASTER_VOLUME
  if(masterPending&&(p[0]&0x20)&&p[2])return MasterLimitResult::AutosaveFailed;
  if(masterPending)return p[3]==0xff?MasterLimitResult::WaitingForSilence:MasterLimitResult::Pending;
  if(observedMasterPending&&saveStatusWord(p+4)!=savesBefore&&!p[2])return MasterLimitResult::Saved;
  return MasterLimitResult::Applied;
}

template<class Read,class Set,class Save,class Wait>
MasterLimitResult applyPagedMasterLimit(float db,Read read,Set set,Save save,Wait wait) {
  CoreWrite target{};
  uint8_t master[4]{}, mode[1]{}, mute[1]{};
  if(!makeCoreVolumeWrite(true,db,target) || !read(0x0550,4,master) ||
     !(coreVolumeReply(master)>=-128 && coreVolumeReply(master)<=0) ||
     !read(0x0551,1,mode) || mode[0]>1 || !read(0x0561,1,mute) || mute[0]>1)
    return MasterLimitResult::Unavailable;
  if(!mute[0] && !set(coreByteWrite(0x0561,1))) return MasterLimitResult::MuteUnconfirmed;
  if((mode[0] && !set(coreByteWrite(0x0551,0))) || !set(target))
    return MasterLimitResult::SaveUnconfirmed;

  // A lost acknowledgement is ambiguous, so never replay the flash action.
  // Only the saved field (and current live value) can confirm the write.
  save(WireRequest{false,0x52,0,0x0500,0});
  for(unsigned attempt=0;attempt<5;++attempt){
    wait(attempt);
    uint8_t saved[4]{},live[4]{},independent[1]{};
    if(read(0x0553,4,saved) && coreWriteMatches(target,saved,4) &&
       read(0x0550,4,live) && coreWriteMatches(target,live,4) &&
       read(0x0551,1,independent) && independent[0]==0) {
      if(mute[0] || set(coreByteWrite(0x0561,0))) return MasterLimitResult::Saved;
      set(coreByteWrite(0x0561,1));
      return MasterLimitResult::RestoreFailed;
    }
  }
  return MasterLimitResult::SaveUnconfirmed; // Do not unmute an uncertain limit.
}

inline bool mergePagedMeters(const Profile &profile,const uint8_t *data,size_t length,CoreStatus &out){
  const size_t channels=size_t(profile.channels.inputs)+profile.channels.outputs;
  if(!profile.paged()||!data||!channels||channels>16||
     length!=channels*2+7||data[length-1]>profile.channels.inputs)return false;
  const size_t offset=channels*2;
  for(size_t i=0;i<channels;++i)out.peaks[i]=uint16_t(data[2*i]|(uint16_t(data[2*i+1])<<8));
  out.cpu0=data[offset];out.cpu1=data[offset+1];
  out.clipFlags=0;
  for(unsigned i=0;i<4;++i)out.clipFlags|=uint32_t(data[offset+2+i])<<(i*8);
  out.activeInputs=data[offset+6];
  return true;
}

class CoreReadSweep {
 public:
  WireRequest request(const Profile &profile) const {
    const uint16_t id = CoreIds[step_];
    return {true,uint8_t(id),uint16_t(id==0x0312 ? pending_.source : 0),
            uint16_t(id & 0xff00),coreLength(step_,profile.meterBytes())};
  }

  bool mergeVerifiedLevel(uint8_t field,const uint8_t *data,size_t length,CoreStatus &live,
                          uint8_t lastSource=7) {
    if(!data) return false;
    if(field==FeedbackPreset){
      if(length!=1||(data[0]>=10&&data[0]!=0xff))return false;
      live.activePreset=data[0];
      if(step_>6)pending_.activePreset=data[0];
      return true;
    }
    if(field==FeedbackSource){
      if(length!=1||data[0]>lastSource)return false;
      if(live.source!=data[0]){
        if(step_>2){pending_={};step_=0;}
        live.source=data[0];
        live.sourceName[0]=0;
        live.rate=0;
      }
      return true;
    }
    if(field==FeedbackMute) {
      if(length!=1 || data[0]>1) return false;
      live.userMute=data[0]!=0;
      if(step_>5) pending_.userMute=live.userMute;
      return true;
    }
    if(length!=4 || (field!=FeedbackMaster && field!=FeedbackUser)) return false;
    const float db=coreVolumeReply(data);
    if(!(db>=-128.0f && db<=0)) return false;
    if(field==FeedbackMaster){
      live.masterDb=db;
      if(step_>3) pending_.masterDb=db;
    }else{
      live.userDb=db;
      if(step_>4) pending_.userDb=db;
    }
    return true;
  }

  bool accept(const Profile &profile, const uint8_t *data, size_t length, CoreStatus &out) {
    const size_t channels = size_t(profile.channels.inputs) + profile.channels.outputs;
    if (!profile.paged() || !channels || channels > 16 || !data ||
        length != request(profile).length) return false;
    switch (step_) {
      case 0:
        for (size_t i = 0; i < length; ++i) {
          const uint8_t c = data[i];
          if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') ||
                (c >= 'a' && c <= 'f'))) return false;
        }
        memcpy(pending_.serial, data, length);
        break;
      case 1:
        pending_.rate = u32(data + 4);
        break;
      case 2:
        if (data[0] > profile.lastSource()) return false;
        pending_.source = data[0];
        break;
      case 3:
      case 4: {
        const uint32_t bits = u32(data);
        if ((bits & 0x7f800000u) == 0x7f800000u) return false;
        float db;
        memcpy(&db, &bits, sizeof(db));
        if (db < -128.0f || (step_ == 4 && db > 0.0f)) return false;
        if (step_ == 3) pending_.masterDb = db;
        else pending_.userDb = db;
        break;
      }
      case 5:
        if (data[0] > 1) return false;
        pending_.userMute = data[0] != 0;
        break;
      case 6:
        if (data[0]>=10 && data[0]!=0xff) return false;
        pending_.activePreset = data[0];
        break;
      case 7:
        for (size_t i=0; i<length && data[i]; ++i)
          pending_.sourceName[i] = data[i]<0x20 || data[i]==0x7f ? ' ' : char(data[i]);
        break;
      case 8: {
        if(!mergePagedMeters(profile,data,length,pending_))return false;
        pending_.valid = true;
        out = pending_;
        pending_ = {};
        step_ = 0;
        return true;
      }
    }
    ++step_;
    return true;
  }

 private:
  static uint32_t u32(const uint8_t *p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
  }
  CoreStatus pending_{};
  uint8_t step_ = 0;
};

struct PagedWrite {
  uint16_t commandId, address, length;
  uint8_t payload[16];
};

inline bool encodeBand(const PanelControls::ChannelMap &map, uint8_t channel, uint8_t band,
                       const PanelControls::BandRecipe &edited, float rate, PagedWrite &out) {
  PanelControls::EqPacket checked{};
  if (PanelControls::packEq(map, channel, band, edited, rate, checked) != PanelControls::Result::Ok)
    return false;
  PagedWrite next{0x0610, uint16_t((uint16_t(channel) << 8) | band), 16, {}};
  next.payload[0] = checked.bytes[2];
  next.payload[1] = checked.bytes[3];
  if (checked.size == 18) {
    next.payload[2] = checked.bytes[16];
    next.payload[3] = checked.bytes[17];
  }
  memcpy(next.payload + 4, checked.bytes + 4, 12);
  out = next;
  return true;
}

inline bool encodeRoute(const PanelControls::ChannelMap &map, const PanelControls::Route &edited,
                        PagedWrite &out) {
  PanelControls::RoutePacket checked{};
  if (PanelControls::packRoute(map, edited, checked) != PanelControls::Result::Ok) return false;
  PagedWrite next{0x0510, uint16_t((uint16_t(edited.input) << 8) | edited.output), 8, {}};
  next.payload[0] = checked.bytes[2];
  next.payload[1] = checked.bytes[3];
  memcpy(next.payload + 4, checked.bytes + 4, 4);
  out = next;
  return true;
}
}
