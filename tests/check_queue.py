"""Compile the actual URL classifier and cached-metadata dispatch with small test doubles."""
from pathlib import Path
root=Path('ytdlp-interface')
gui=(root/'gui.cpp').read_text('utf-8-sig')
bot=(root/'gui_bottom.cpp').read_text('utf-8-sig')
close=(root/'gui_make.cpp').read_text('utf-8-sig')
def extract(s, a, b):
    start=s.index(a)
    return s[start:s.index(b,start)]
url=extract(gui, 'bool GUI::is_ytchan(', 'bool GUI::is_scplaylist(')
cache=extract(bot[bot.index('void GUI::gui_bottom::from_json'):], 'if(j.contains("vidinfo"))', 'if(j.contains("playsel_string"))')
prompt=extract(close[close.index('events().unload('):],'if(g_exiting) return;', 'for(auto &bottom : bottoms)')
Path("cases.cpp").write_text(r"""
#include "json.hpp"
#include <cassert>
#include <string_view>
#include <iostream>
#ifdef _WIN32
#include "queue_text.hpp"
#endif
using json=nlohmann::json;
struct GUI { static bool is_ytchan(std::wstring url); };
""" + url + """
struct cache {
    bool is_ytlink=true, is_ytchan=false, playlist=false;
    bool is_playlist() const { return playlist; }
    json vidinfo,playlist_info;
    void read(const json &j) {
""" + cache + """
        }
    }
};
#ifdef _WIN32
struct close_test {
    bool g_exiting=false, queue_loaded=true, queue_write_failed=true, queue_exit_prompt=false;
    struct {bool cancel=false;} arg;
    struct {bool active=false; bool joinable(){return active;}} thr_queue_remove;
    bool save=false, nested=false;
    bool queue_save(){return save;}
    HWND hwnd=nullptr;
    int reply=IDNO;
    int MessageBoxW(HWND, const wchar_t *, const wchar_t *, int flags) {
        assert(flags & MB_DEFBUTTON2);
        assert(queue_exit_prompt && !g_exiting);
        close();
        nested=arg.cancel; arg.cancel=false;
        return reply;
    }
    void close(){
""" + prompt + r"""
    }
};
#endif
int main(){
    assert(!GUI::is_ytchan(L"https://www.youtube.com/watch?app=desktop&v=xyz"));
    assert(!GUI::is_ytchan(L"https://youtube.com/watch?v=xyz"));
    assert(!GUI::is_ytchan(L"https://www.youtube.com/shorts/xyz"));
    assert(GUI::is_ytchan(L"https://www.youtube.com/@handle/streams"));
    assert(GUI::is_ytchan(L"https://www.youtube.com/channel/UCxyz"));
    cache c, channel, playlist, mixed, existing;
    channel.is_ytchan=true; playlist.playlist=true;
    json v={{"playlist_info",{{"formats",json::array()}}}};
    c.read(v); channel.read(v); playlist.read(v);
    assert(c.vidinfo.contains("formats") && c.playlist_info.empty());
    assert(channel.vidinfo.empty() && playlist.vidinfo.empty());
    v["vidinfo"]={{"id","current"}};
    existing.read(v); assert(existing.vidinfo.at("id")=="current");
    v.erase("vidinfo"); v["playlist_info"]["entries"]=json::array();
    mixed.read(v); assert(mixed.vidinfo.empty());
    std::cout<<"URL classification and metadata recovery OK"<<std::endl;
#ifdef _WIN32
    close_test refuse, allow, retry, busy;
    refuse.close(); assert(refuse.arg.cancel && !refuse.g_exiting && refuse.nested);
    allow.reply=IDYES; allow.close(); assert(allow.g_exiting && allow.nested);
    retry.save=true; retry.close(); assert(retry.g_exiting && !retry.nested);
    busy.thr_queue_remove.active=true; busy.close(); assert(busy.arg.cancel && !busy.g_exiting);
    std::cout<<"Failed index save: retry, cancel, confirm and reentry OK"<<std::endl;
    const std::string orig="配信 🎬 𠮷";
    const std::string nana="配信 \xed\xa0\xbc\xed\xbe\xac \xed\xa1\x82\xed\xbe\xb7";
    assert(queue_text::display(orig)==nana);
    assert(queue_text::display(nana)==nana);
    for(auto s:{orig,nana}){
        const auto out=json::parse(json(queue_text::storage(s)).dump()).get<std::string>();
        assert(out==orig);
    }
    assert(json::accept(json(queue_text::storage("bad\xa0" "byte")).dump()));
    std::cout<<"Emoji, legacy surrogate pairs, malformed labels and JSON round trips OK"<<std::endl;
#endif
}
""", encoding="utf8")
