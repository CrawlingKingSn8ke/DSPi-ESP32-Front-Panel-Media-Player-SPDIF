"""Exercise the sketch's SMB page cache, artwork admission and stop guard."""
import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--zig", type=Path, required=True)
args = parser.parse_args()
src = Path(__file__).resolve().parents[1] / "firmware" / "DSPi_ESP32_Front_Panel_v1_1_2"
panel = (src / "NetworkPlayerPanel.inc").read_text(encoding="utf-8")

fixture = r"""
#include "SmbBrowser.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <string>
static uint32_t now=100;
static uint32_t millis(){return now;}
static unsigned menuIndex=0,mediaBrowserTopRow=0,marqueeResets=0,freed=0;
static void resetMediaMarquee(){++marqueeResets;}
void SmbLibrary::Browser::freeResponse(BrowseResponse* p){if(p){++freed;delete p;}}
namespace SmbPlayer {enum class State{Stopped,Playing};}
namespace NetworkPanel {
struct Core {
 struct Track{uint32_t share=1,revision=2;std::string path="Album/Song.flac";} track;
 bool playing=true,owns=true;
 unsigned stopCalls=0;
 const Track& current()const{return track;}
 bool ownsAudio()const{return owns;}
 SmbPlayer::State state()const{return playing?SmbPlayer::State::Playing:SmbPlayer::State::Stopped;}
 void stopPlayback(){++stopCalls;}
};
struct Audio {bool quiet=false,reader=true;bool stopped()const{return quiet;}bool source()const{return reader;}};
struct Artwork {
 bool quiet=true,accept=false;unsigned starts=0,cancels=0;
 bool stopped()const{return quiet;}
 void cancel(){++cancels;}
 uint16_t* take(uint32_t&){return nullptr;}
 bool start(const SmbLibrary::Share&,const char*,uint32_t,const char*){++starts;return accept;}
};
struct Browser {bool quiet=false;unsigned cancels=0;void cancel(){++cancels;}bool stopped()const{return quiet;}};
struct Navigation {
 const char* key="";const char* folder="Album";
 const char* path()const{return folder;}
 const char* after()const{return key;}
};
struct State {
 SmbLibrary::Settings settings;Navigation nav;Browser browser;Core core;Audio audio;Artwork artwork;
 SmbLibrary::BrowseResponse *page=nullptr,*cachedPage=nullptr;
 uint16_t* artPixels=nullptr;
 std::string artFolder;
 uint32_t pageAt=0,cachedPageAt=0,generation=0,artShare=0,artRevision=0,artGeneration=0,artChangedAt=0,artRetryAt=0;
 unsigned selected=0,restoreRow=1;
 uint8_t artAdmissionFailures=0;
 bool wantBrowse=false,queueWanted=true,guardDraining=false,closing=false,artAttempted=false;
};
static State* state=nullptr;
static bool ready(){return !state->guardDraining;}
static bool bufferHealthy(){return true;}
static const SmbLibrary::Share* currentShare(){return &state->settings.shares[0];}
static std::string folderOf(const std::string& path){return path.substr(0,path.rfind('/'));}
"""
fixture += panel[panel.index("static void clearPage()"):panel.index("static void stop()")]
fixture += panel[panel.index("static bool browseMatches("):panel.index("static SmbPlayer::Track track(")]
fixture += panel[panel.index("static void resetArtAdmission("):panel.index("bool networkOwnsPage(")]
fixture += panel[panel.index("bool networkMediaGuardQuiet()"):panel.index("bool networkTogglePlayback()")]
fixture += r"""
int main(){
 using namespace NetworkPanel;
 State s;state=&s;s.settings.shares[0].id=1;s.settings.shares[0].revision=2;
 auto make=[](const char* after){
  auto* p=new SmbLibrary::BrowseResponse;
  p->share=1;p->revision=2;p->page.count=6;strcpy(p->path,"Album");strcpy(p->after,after);return p;
 };
 s.page=make("");s.pageAt=now;s.nav.key="last-name";
 requestBrowse(true,1);
 assert(!s.page&&s.cachedPage&&s.wantBrowse);
 s.page=make("last-name");s.pageAt=++now;s.nav.key="";
 requestBrowse(true,5);
 assert(s.page&&s.cachedPage&&!s.wantBrowse&&menuIndex==5&&s.cachedPageAt==101);
 s.nav.key="last-name";now+=10001;
 requestBrowse(true,1);
 assert(!s.page&&s.wantBrowse&&freed==1);
 s.page=make("last-name");s.pageAt=now;s.cachedPageAt=now;
 s.nav.key="";s.settings.shares[0].revision=3;
 requestBrowse(true,1);assert(!s.page&&s.wantBrowse&&freed==2);
 requestBrowse();assert(!s.page&&!s.cachedPage&&freed==3);
 assert(!networkStopForMediaGuard()&&s.guardDraining&&!s.wantBrowse&&!s.queueWanted);
 assert(!networkStopForMediaGuard()&&s.core.stopCalls==1);
 s.core.playing=s.core.owns=false;s.audio.quiet=true;s.audio.reader=false;
 s.browser.quiet=true;s.artwork.quiet=false;
 assert(!networkStopForMediaGuard()); // Audio quiet, artwork still owns I/O.
 s.artwork.quiet=true;assert(networkStopForMediaGuard()&&!s.guardDraining);
 s.core.owns=true;serviceArt(now);
 now+=1500;serviceArt(now);assert(s.artwork.starts==1&&!s.artAttempted);
 ++now;serviceArt(now);assert(s.artwork.starts==1);
 now+=800;s.artwork.accept=true;serviceArt(now);
 assert(s.artwork.starts==2&&s.artAttempted);
 now+=800;serviceArt(now);assert(s.artwork.starts==2);
 puts("SMB exact-key and expiring cache, nonblocking guard and bounded artwork admission PASS");
}
"""

with tempfile.TemporaryDirectory() as folder:
    code = Path(folder) / "audit.cpp"
    exe = Path(folder) / "audit.exe"
    code.write_text(fixture, encoding="utf-8")
    subprocess.run([str(args.zig), "c++", "-std=c++17", "-I", str(src),
                    str(code), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
