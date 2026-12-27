#include "ui.hpp"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#include "lan_web.hpp"
#endif
#include "session.hpp"
#include "navigation.hpp"
#include "materials.hpp"

#include <SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string_view>

namespace qb {
namespace {
constexpr int W = 1200, H = 760;
constexpr SDL_Color ink{245,243,229,255}, muted{177,202,207,255},
    dim{136,159,168,255}, base{7,18,26,255}, surface{13,32,43,255},
    panel{24,50,62,255}, edge{67,102,115,255}, mint{111,239,197,255},
    gold{255,202,112,255}, red{255,148,133,255};
constexpr std::array<SDL_Color, 8> paints{mint, {255,181,99,255}, {136,176,255,255},
    {249,144,177,255}, {193,161,249,255}, {251,229,125,255}, {110,218,237,255}, {255,140,111,255}};
constexpr std::array<std::string_view, 8> avatars{
    "Moos", "Glut", "Kobalt", "Koralle", "Orbit", "Komet", "Frost", "Kupfer"
};
constexpr std::array<std::string_view, 3> botLevels{"Locker", "Normal", "Hart"};
constexpr std::array<std::string_view, 7> itemNames{"Bombenlimit", "Tempo", "Reichweite", "Fernzünder", "Bombenkick", "Bombensprung", "Gasbombe"};
constexpr std::array<SDL_Scancode, 6> defaultKeys{
    SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
    SDL_SCANCODE_LCTRL, SDL_SCANCODE_LSHIFT
};
enum class Page { Welcome, Browse, Setup, Lobby, Match, Practice };

SDL_Color alpha(SDL_Color color, int opacity) {
    color.a = static_cast<Uint8>(std::clamp(opacity, 0, 255));
    return color;
}
SDL_Color tint(SDL_Color color, float scale) {
    return {static_cast<Uint8>(std::min(255.0f, color.r * scale)),
            static_cast<Uint8>(std::min(255.0f, color.g * scale)),
            static_cast<Uint8>(std::min(255.0f, color.b * scale)), color.a};
}
std::filesystem::path appPath() {
#ifdef __EMSCRIPTEN__
    return "/";
#else
    char* path = SDL_GetBasePath();
    auto result = path ? std::filesystem::path(reinterpret_cast<const char8_t*>(path)) : std::filesystem::current_path();
    SDL_free(path);
    return result;
#endif
}
std::filesystem::path preferencesPath() {
    char* path = SDL_GetPrefPath("QBomber", "QBomber");
    auto result = path ? std::filesystem::path(reinterpret_cast<const char8_t*>(path)) / "settings.txt" : std::filesystem::path("qbomber-settings.txt");
    SDL_free(path);
    return result;
}

struct Preferences {
    std::filesystem::path path{preferencesPath()};
    std::string name;
    int avatar{}, effects{100}, music{100};
    GameOptions rules;
    bool fullscreen{true}, calm{};
    std::array<SDL_Scancode, 6> keys{defaultKeys};
    void load() {
        std::ifstream in(path);
        bool legacyFlag{};
        in >> std::quoted(name) >> avatar >> effects >> music >> legacyFlag;
        avatar = std::clamp(avatar, 0, 7); effects = std::clamp(effects, 0, 100); music = std::clamp(music, 0, 100);
        for (auto& key : keys) {
            int value;
            if (in >> value && value > SDL_SCANCODE_UNKNOWN && value < SDL_NUM_SCANCODES)
                key = static_cast<SDL_Scancode>(value);
        }
        // Upgrade the original paired defaults while keeping customized levels.
        int audioRevision{};
        bool storedMode;
        if (in >> storedMode) fullscreen = storedMode;
        if (!(in >> audioRevision) && effects == 70 && music == 38) effects = music = 100;
        in >> calm >> rules.dropLoot >> rules.tunnelPercent;
        rules.tunnelPercent=(std::clamp(rules.tunnelPercent,0,25)+2)/5*5;
    }
    void save() const {
        std::ofstream out(path);
        out << std::quoted(name) << ' ' << avatar << ' ' << effects << ' ' << music << " 0";
        for (auto key : keys) out << ' ' << key;
        out << ' ' << fullscreen << " 1 " << calm << ' ' << rules.dropLoot << ' ' << rules.tunnelPercent << "\n";
    }
};

enum Cue { Music, Place, Blast, Finish, Pickup, Death, Navigate, Confirm, Battle, Fanfare, CueCount };
class Audio {
    // All assets are authored at 32 kHz. Let SDL convert the mixed stream
    // for the output device instead of resampling several minutes at startup.
    static constexpr int sampleRate=32000;
public:
    ~Audio() { if (device_) SDL_CloseAudioDevice(device_); }
    void open(const std::filesystem::path& path) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return;
        SDL_AudioSpec desired{};
        desired.freq = sampleRate; desired.format = AUDIO_F32SYS; desired.channels = 2;
        desired.samples = 256; desired.userdata = this; desired.callback = callback;
        device_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &format_, 0);
        if (!device_) return;
        constexpr std::array filenames{"music.wav", "place.wav", "blast.wav", "finish.wav", "pickup.wav",
            "death.wav", "nav.wav", "confirm.wav", "battle.wav", "fanfare.wav"};
        for (size_t i = 0; i < filenames.size(); ++i) load(path / filenames[i], clips_[i]);
    }
    void start() {
        if (device_) SDL_PauseAudioDevice(device_,0);
    }
    std::string_view status() const {
        if (!device_) return "Kein Audiogerät verfügbar.";
        if (!std::ranges::all_of(clips_, [](const auto& clip) { return !clip.empty(); }))
            return "Audiodateien unvollständig.";
        return {};
    }
    void levels(int music, int effects) {
        if (!device_) return;
        SDL_LockAudioDevice(device_);
        music_ = music / 100.0f; effects_ = effects / 100.0f;
        SDL_UnlockAudioDevice(device_);
    }
    enum class MusicMode { Menu, Round, Result };
    void stopFanfare() {
        if (!device_) return;
        SDL_LockAudioDevice(device_);
        voices_.back()={};
        SDL_UnlockAudioDevice(device_);
    }
    void setMusic(MusicMode mode) {
        if (!device_) return;
        SDL_LockAudioDevice(device_);
        if (mode==MusicMode::Round) battlePosition_=0;
        if (mode==MusicMode::Result) {
            finishPosition_=0;
            fadeBattle_=mode_==MusicMode::Round;
            battleMix_=0;
            if (clips_[Finish].empty() || effects_==0) mode=MusicMode::Menu;
        }
        voices_.back()={};
        mode_=mode;
        SDL_UnlockAudioDevice(device_);
    }
    void play(size_t clip, float gain=1.0f, float pan=0.0f) {
        if (!device_ || clips_[clip].empty()) return;
        SDL_LockAudioDevice(device_);
        // Reserve the last channel for the five-second gas countdown.
        auto end = voices_.end()-1;
        auto voice = clip==Fanfare ? end : std::find_if(voices_.begin(),end, [](const Voice& v) { return !v.clip; });
        if (voice == end && clip!=Fanfare) voice = voices_.begin();
        *voice = {clip, 0, {gain*(1-std::max(0.0f,pan)), gain*(1+std::min(0.0f,pan))}};
        SDL_UnlockAudioDevice(device_);
    }
private:
    struct Voice {
        size_t clip{}, position{};
        std::array<float,2> gain{};
    };
    SDL_AudioDeviceID device_{};
    SDL_AudioSpec format_{};
    std::array<std::vector<float>, CueCount> clips_;
    std::array<Voice, 9> voices_{};
    size_t musicPosition_{}, battlePosition_{}, finishPosition_{};
    MusicMode mode_{MusicMode::Menu};
    float battleMix_{};
    bool fadeBattle_{};
    static float nextSample(const std::vector<float>& clip, size_t& pos) {
        if (clip.empty()) return 0;
        float value=clip[pos++];
        if (pos==clip.size()) pos=0;
        return value;
    }
    float music_{0.25f}, effects_{0.55f};

    void load(const std::filesystem::path& path, std::vector<float>& output) {
        auto filename = path.u8string();
        SDL_AudioSpec source{};
        Uint8* bytes{}; Uint32 length{};
        if (!SDL_LoadWAV(reinterpret_cast<const char*>(filename.c_str()), &source, &bytes, &length)) return;
        auto* converter = SDL_NewAudioStream(source.format, source.channels, source.freq,
                                             format_.format, format_.channels, format_.freq);
        if (converter && SDL_AudioStreamPut(converter, bytes, static_cast<int>(length)) == 0 &&
            SDL_AudioStreamFlush(converter) == 0) {
            int available = SDL_AudioStreamAvailable(converter);
            if (available > 0) {
                output.resize(available / sizeof(float));
                int read = SDL_AudioStreamGet(converter, output.data(), static_cast<int>(output.size() * sizeof(float)));
                output.resize(read > 0 ? (read / sizeof(float)) & ~size_t{1} : 0);
            }
        }
        if (converter) SDL_FreeAudioStream(converter);
        SDL_FreeWAV(bytes);
    }
    static void callback(void* data, Uint8* stream, int length) {
        auto& self = *static_cast<Audio*>(data);
        auto* sample = reinterpret_cast<float*>(stream);
        for (size_t i = 0; i < static_cast<size_t>(length) / sizeof(float); ++i) {
            float value=0;
            if (self.mode_==MusicMode::Result) {
                // Keep the fanfare separate from menu music and interrupt it on rematch.
                constexpr float fadeSamples=sampleRate*2*.07f;
                float fade=1.f-self.finishPosition_/fadeSamples;
                if (self.fadeBattle_ && fade>0) value=fade*self.music_*nextSample(self.clips_[Battle],self.battlePosition_);
                value+=self.effects_*self.clips_[Finish][self.finishPosition_++];
                if (self.finishPosition_==self.clips_[Finish].size()) {
                    self.mode_=MusicMode::Menu;
                    self.battleMix_=0;
                }
            } else {
                if (i%2==0) {
                    constexpr float step=1.f/(sampleRate*.18f);
                    self.battleMix_=std::clamp(self.battleMix_+(self.mode_==MusicMode::Menu?-step:step),0.f,1.f);
                }
                float mix=self.battleMix_;
                if (mix<1) value+=(1-mix)*nextSample(self.clips_[Music],self.musicPosition_);
                if (mix>0) value+=mix*nextSample(self.clips_[Battle],self.battlePosition_);
                value*=self.music_*(self.voices_.back().clip ? .35f : 1.f);
            }
            for (Voice& voice : self.voices_) {
                if (!voice.clip) continue;
                const auto& clip = self.clips_[voice.clip];
                value += clip[voice.position++] * self.effects_ * voice.gain[i%2];
                if (voice.position == clip.size()) voice = {};
            }
            // Soft knee keeps overlapping bursts from clipping.
            float peak = std::abs(value);
            if (peak > .8f) value = std::copysign(1.0f - .04f/(peak-.6f),value);
            sample[i] = value;
        }
    }
};

struct AlphaTexture {
    SDL_Texture* image{};
    bool loadMask(SDL_Renderer* renderer, std::istream& in, int width, int height) {
        std::vector<unsigned char> opacity(width * height);
        if (!in.read(reinterpret_cast<char*>(opacity.data()), opacity.size())) return false;
        std::vector<uint32_t> pixels(opacity.size());
        for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = uint32_t(opacity[i]) << 24 | 0xffffffu;
        image = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, width, height);
        if (!image) return false;
        SDL_UpdateTexture(image, nullptr, pixels.data(), width * 4);
        SDL_SetTextureBlendMode(image, SDL_BLENDMODE_BLEND);
        return true;
    }
    ~AlphaTexture() { if (image) SDL_DestroyTexture(image); }
};
struct Font : AlphaTexture {
    std::array<uint8_t, 224> advance{};
    bool load(SDL_Renderer* renderer, const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        in.read(reinterpret_cast<char*>(advance.data()), advance.size());
        return loadMask(renderer,in,16*56,14*64);
    }
};
int glyph(std::string_view text, size_t& cursor) {
    unsigned code = static_cast<unsigned char>(text[cursor++]);
    if (code >= 0xc2 && code <= 0xc3 && cursor < text.size()) {
        unsigned next = static_cast<unsigned char>(text[cursor]);
        if ((next & 0xc0) == 0x80) { ++cursor; code = (code & 0x1f) * 64 + (next & 0x3f); }
    } else if (code >= 0x80) {
        while (cursor < text.size() && (static_cast<unsigned char>(text[cursor]) & 0xc0) == 0x80) ++cursor;
        code = '?';
    }
    return code >= 32 && code <= 255 ? static_cast<int>(code) - 32 : '?' - 32;
}

struct App {
    SDL_Window* window;
    SDL_Renderer* renderer;
    Font regular, heavy;
    // Lato Black at 328 px, rasterized as one word to preserve kerning.
    AlphaTexture title;
    static constexpr int titleWidth=1695, titleHeight=287, titleSplit=280;
    Materials materials;
    Audio audio;
    Preferences prefs;
    Session session;
#ifndef __EMSCRIPTEN__
    LanWeb web;
    int webPort{};
#endif
    Page page{Page::Welcome};
    ScreenState previous{ScreenState::Offline};
    bool running{true}, click{}, options{}, local{}, keyboardFocus{true};
    bool enter{}, escape{}, bombPressed{}, remotePressed{}, nextSpectator{};
    bool gasPlaced{};
    Game practice;
    double practiceTime{}, respawnAt{}, pageSince{}, focusSince{}, startup{}, quitSince{-1};
    bool practiceBomb{}, practiceRemote{}, nativeFade{}, introDone{};
    SDL_Texture* art{};
    int inset{}, preferredX{}, group{};
    bool mouseMode{}, selectAll{}, leaving{};
    std::optional<Control> returnFocus, homeFocus, defaultFocus;
    Page returnPage{Page::Welcome};
    ~App() { if (art) SDL_DestroyTexture(art); }
    void loadArt(const std::filesystem::path& path) {
        auto file=path.u8string();
        if (auto* bitmap=SDL_LoadBMP(reinterpret_cast<const char*>(file.c_str()))) {
            art=SDL_CreateTextureFromSurface(renderer,bitmap);
            if (art) SDL_SetTextureBlendMode(art,SDL_BLENDMODE_BLEND);
            SDL_FreeSurface(bitmap);
        }
    }
    std::vector<Control> controls;
    std::optional<Control> focus;
    bool settingsLayer{}, activate{}, pendingDefault{};
    struct Elimination { Fighter fighter; double start; };
    std::vector<Elimination> eliminations;
    std::vector<uint32_t> livingIds;
    static constexpr double deathDuration = 1.45;
    double roundStarted{-10}, watchAfter{}, showResultAt{}, lastPlacementSound{-10}, lastDeathSound{-10};
    bool resultPlayed{};
    int bind{-1}, offset{}, lobbyLimit{64}, spectator{};
    float mx{}, my{};
    double time{}, noticeUntil{}, pickupUntil{}, lastExplosionSound{-10};
    int canvasWidth{W};
    uint16_t lastPickup{};
    Tile pickupIcon{Floor};
    std::string pickupMessage;
    std::string address, notice;
    uint32_t seenRound{}, lastPlaced{}, lastBlast{};
    std::vector<std::string> hostAddresses;

    App(SDL_Window* w, SDL_Renderer* r) : window(w), renderer(r) { prefs.load(); }

    void color(SDL_Color c) { SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a); }
    void rect(float x, float y, float w, float h, SDL_Color c) {
        SDL_FRect r{x+inset,y,w,h}; color(c); SDL_RenderFillRectF(renderer,&r);
    }
    void outline(float x, float y, float w, float h, SDL_Color c) {
        SDL_FRect r{x+inset,y,w,h}; color(c); SDL_RenderDrawRectF(renderer,&r);
    }
    void line(float x, float y, float xx, float yy, SDL_Color c) {
        color(c); SDL_RenderDrawLineF(renderer, x+inset, y, xx+inset, yy);
    }
    void oval(float x, float y, float rx, float ry, SDL_Color c) {
        color(c);
        for (int dy = -static_cast<int>(ry); dy <= ry; ++dy) {
            float fraction = dy / std::max(ry, 1.0f);
            float dx = rx * std::sqrt(std::max(0.0f, 1 - fraction * fraction));
            SDL_RenderDrawLineF(renderer, x+inset-dx, y+dy, x+inset+dx, y+dy);
        }
    }
    float width(std::string_view value, float size, bool bold = false) const {
        const auto& font = bold ? heavy : regular;
        float len = 0;
        for (size_t i = 0; i < value.size();) len += font.advance[glyph(value, i)] * size / 48;
        return len;
    }
    void text(float x, float y, std::string_view value, float size, SDL_Color c = ink, bool bold = false, float max = 2000) {
        const auto& font = bold ? heavy : regular;
        SDL_SetTextureColorMod(font.image, c.r, c.g, c.b);
        SDL_SetTextureAlphaMod(font.image, c.a);
        float start = x;
        for (size_t i = 0; i < value.size();) {
            int g = glyph(value, i);
            float adv = font.advance[g] * size / 48;
            if (x + adv > start + max) break;
            SDL_Rect src{g % 16 * 56, g / 16 * 64, 56, 64};
            SDL_FRect dst{x+inset, y, 56 * size / 48, 64 * size / 48};
            SDL_RenderCopyF(renderer, font.image, &src, &dst);
            x += adv;
        }
    }
    std::string shortLabel(std::string_view value,float size,float limit) const {
        if (width(value,size,true)<=limit) return std::string(value);
        float used=width("...",size,true);
        size_t i=0;
        while (i<value.size()) {
            auto begin=i;
            used+=heavy.advance[glyph(value,i)]*size/48;
            if (used>limit) return std::string(value.substr(0,begin))+"...";
        }
        return std::string(value);
    }
    void centered(float x, float y, std::string_view value, float size, SDL_Color c = ink, bool bold = false) {
        text(x - width(value, size, bold) / 2, y, value, size, c, bold);
    }
    bool hovered(float x, float y, float w, float h) const {
        return mouseMode && mx >= x && mx < x + w && my >= y && my < y + h;
    }
    void setFocus(std::optional<Control> next, bool keepColumn=false) {
        if (focus!=next) { selectAll=false; focusSince=time; }
        focus=next;
        if (!keepColumn && focus) preferredX=focus->x;
        keyboardFocus=focus && focus->field;
        if (keyboardFocus) SDL_StartTextInput(); else SDL_StopTextInput();
    }
    void resetFocus() {
        setFocus({});
        controls.clear();
        defaultFocus.reset();
        pendingDefault=activate=enter=false;
    }
    void navigate(SDL_Scancode key, bool reverse) {
        if (controls.empty()) return;
        Nav nav=key==SDL_SCANCODE_TAB ? (reverse?Nav::Previous:Nav::Next) :
            key==SDL_SCANCODE_LEFT ? Nav::Left : key==SDL_SCANCODE_RIGHT ? Nav::Right :
            key==SDL_SCANCODE_UP ? Nav::Up : Nav::Down;
        auto next=focus ? navigateMenu(controls,*focus,nav,preferredX) : controls.front();
        mouseMode=false;
        if (focus==next) return;
        setFocus(next,true);
        audio.play(Navigate);
    }
    bool pressed(float x, float y, float w, float h, bool field=false) {
        if (options!=settingsLayer) return false;
        Control control{int(x+w/2),int(y+h/2),int(w),int(h),field,group};
        controls.push_back(control);
        if (pendingDefault || (field && !defaultFocus)) {
            defaultFocus=control;
            pendingDefault=false;
        }
        if (!(click && hovered(x,y,w,h)) && !(activate && focus==control)) return false;
        setFocus(control);
        click=activate=false;
        audio.play(Confirm);
        return true;
    }
    void finishFocus() {
        if (controls.empty()) return;
        std::ranges::stable_sort(controls,[](auto a,auto b) {
            return a.y==b.y ? a.x<b.x : a.y<b.y;
        });
        if (!focus || std::ranges::find(controls,*focus)==controls.end()) {
            auto next=defaultFocus.value_or(controls.front());
            // A disabled +/- button or page arrow hands focus to its sibling.
            if (focus) for (auto c:controls)
                if (c.group==focus->group && std::abs(c.y-focus->y)<=5) { next=c; break; }
            setFocus(next);
        }
        const auto c=*focus;
        float l=c.x-c.w/2,t=c.y-c.h/2;
        float grow=prefs.calm?0.f:3.f*(1-ease(time-focusSince,.13));
        outline(l-3-grow,t-3-grow,c.w+6+2*grow,c.h+6+2*grow,gold);
        outline(l-4,t-4,c.w+8,c.h+8,alpha(gold,150));
        rect(l-3,t+c.h*.28f,4,c.h*.44f,gold);
    }
    enum class ButtonStyle { Normal, Back, Done };
    bool backButton(float x, float y, float w, std::string_view label, float h=47) {
        return button(x,y,w,label,false,true,h,ButtonStyle::Back);
    }
    bool button(float x, float y, float w, std::string_view label, bool primary = false, bool active = true,
                float h = 47, ButtonStyle style=ButtonStyle::Normal) {
        bool hot = hovered(x,y,w,h) && active && options==settingsLayer;
        SDL_Color fill = primary && active ? (hot ? tint(mint, 1.12f) : mint) : (hot ? tint(panel, 1.32f) : panel);
        SDL_Color border=primary && active ? mint : edge;
        SDL_Color caption=!active ? dim : primary ? base : ink;
        if (style==ButtonStyle::Back && active) {
            fill=hot ? SDL_Color{142,48,54,255} : SDL_Color{89,35,42,255};
            border=hot ? red : SDL_Color{206,84,86,255};
            caption={255,220,215,255};
        }
        Control target{int(x+w/2),int(y+h/2),int(w),int(h),false,group};
        // Resolve Esc on the visible layer only, including a newly opened menu.
        if (escape && active && options==settingsLayer && style!=ButtonStyle::Normal) {
            escape=false;
            if (focus!=target) audio.play(Navigate);
            setFocus(target);
        }
        if (!prefs.calm && hot && options==settingsLayer) {
            if (hoverTarget!=target) { hoverTarget=target; hoverSince=time; }
            hoverSeen=true;
            float amount=ease(time-hoverSince,.12);
            fill=tint(fill,.89f+.11f*amount);
        }
        if (!prefs.calm && active && focus==target && options==settingsLayer)
            fill=tint(fill,1.f+.18f*(1.f-ease(time-focusSince,.16)));
        float font=std::min(h<37 ? 16.f : 19.f,19.f*(w-12)/std::max(1.f,width(label,19,true)));
        rect(x,y+3,w,h,tint(fill,.42f));
        rect(x,y,w,h,fill);
        rect(x+1,y+1,w-2,h*.45f,alpha(ink,hot?15:7));
        outline(x,y,w,h,border);
        if (primary && active && w>185 && h>=44) {
            float cx=x+w-25,cy=y+h*.5f;
            for (float j : {-1.f,0.f,1.f}) {
                line(cx-4+j,cy-6,cx+2+j,cy,base);
                line(cx+2+j,cy,cx-4+j,cy+6,base);
            }
        }
        centered(x+w/2,y+(h-font*1.25f)/2,label,font,caption,true);
        return active && pressed(x,y,w,h);
    }
    void flash(std::string value) { notice = std::move(value); noticeUntil = time + 4; }
    void field(float x, float y, float w, const std::string& value, std::string_view placeholder) {
        if (pressed(x,y,w,54,true)) selectAll=false;
        rect(x,y,w,54,base);
        outline(x,y,w,54,keyboardFocus ? mint : edge);
        std::string_view visible=value.empty()?placeholder:std::string_view(value);
        while (!visible.empty() && width(visible,21)>w-35) {
            size_t n=0; glyph(visible,n); visible.remove_prefix(n);
        }
        if (selectAll && keyboardFocus && !value.empty()) rect(x+14,y+10,width(visible,21)+5,33,tint(mint,.38f));
        text(x+16,y+12,visible,21,value.empty()?dim:ink);
        if (keyboardFocus && !selectAll && std::fmod(time,1.0)<.68)
            rect(x+17+(value.empty()?0:width(visible,21)),y+15,2,24,mint);
    }
    std::string keyName(size_t index) const {
        auto key = prefs.keys[index];
        switch (key) {
        case SDL_SCANCODE_LCTRL: return "Strg links";
        case SDL_SCANCODE_LSHIFT: return "Shift links";
        case SDL_SCANCODE_UP: return "Hoch";
        case SDL_SCANCODE_DOWN: return "Runter";
        case SDL_SCANCODE_LEFT: return "Links";
        case SDL_SCANCODE_RIGHT: return "Rechts";
        default: return SDL_GetScancodeName(key);
        }
    }
    void keycap(float x, float y, float w, size_t key, bool held = false) {
        rect(x,y+3,w,34,base);
        rect(x,y,w,34,held ? mint : panel);
        outline(x,y,w,34,held ? mint : edge);
        centered(x+w/2,y+6,shortLabel(keyName(key),15,w-8),15,held ? base : ink,true);
    }
    void arrow(float x,float y,int direction,float radius,SDL_Color color) {
        constexpr int dx[]{0,0,-1,1}, dy[]{-1,1,0,0};
        auto stroke=[&](float a,float b,float c,float d) {
            line(x+a*dx[direction]-b*dy[direction],y+a*dy[direction]+b*dx[direction],
                 x+c*dx[direction]-d*dy[direction],y+c*dy[direction]+d*dx[direction],color);
        };
        for (int i=-1;i<=1;++i) {
            stroke(-radius,i,radius,i);
            for (int sign:{-1,1}) stroke(radius+i,0,i,sign*radius);
        }
    }
    void keyboard(float left,float top,bool edit=false) {
        const auto* state=SDL_GetKeyboardState(nullptr);
        constexpr int columns[]{1,1,0,2};
        for (int i=0;i<6;++i) {
            bool action=i>=4;
            float x=left+(action?0:296+68*columns[i]), y=top+((i==0 || i==5)?0:60);
            float w=action?126:56, h=46;
            if (edit && pressed(x,y,w,h)) bind=i;
            bool waiting=edit && bind==i;
            auto key=prefs.keys[i];
            bool down=state[key] && options==edit && !keyboardFocus;
            bool hot=edit && hovered(x,y,w,h);
            SDL_Color fg=waiting || down?base:ink;
            rect(x,y+5,w,h,down?base:edge);
            if (down) y+=4;
            rect(x,y,w,h,waiting?gold:down?mint:tint(panel,hot?1.65f:1.2f));
            outline(x,y,w,h,hot?mint:muted);
            bool custom=!action && key!=defaultKeys[i];
            float cx=x+w/2, cy=y+h/2;
            if (waiting) centered(cx,y+8,"...",19,fg,true);
            else if (key>=SDL_SCANCODE_RIGHT && key<=SDL_SCANCODE_UP) {
                int dir=key==SDL_SCANCODE_RIGHT?3:key==SDL_SCANCODE_LEFT?2:key==SDL_SCANCODE_DOWN?1:0;
                arrow(cx,cy+(custom?6:0),dir,custom?7:10,fg);
            } else {
                auto name=key==SDL_SCANCODE_LCTRL?"Strg":key==SDL_SCANCODE_LSHIFT?"Shift":keyName(i);
                int size=action?19:15;
                centered(cx,cy+(custom?6:0)-size*.65f,shortLabel(name,size,w-6),size,fg,true);
            }
            if (custom && !waiting) arrow(cx,y+9,i,4,down?base:mint);
            if (i==4) charge(x+w+37,cy+2,51,100);
            if (i==5) itemIcon(x+w+20,cy-17,34,Remote);
        }
    }
    void pilot(float x, float y, float side, uint8_t design, Direction facing, bool own, bool moving = false) {
        SDL_Color shell = paints[design % paints.size()];
        moving &= !prefs.calm;
        float bob = moving ? static_cast<float>(std::sin(time * 22)) * side * .037f : 0;
        oval(x,y+side*.24f,side*.37f,side*.13f,alpha(base,195));
        if (own) {
            oval(x,y+side*.23f,side*.44f,side*.14f,alpha(mint,195));
            oval(x,y+side*.22f,side*.38f,side*.09f,base);
        }
        y += bob;
        float stance = side*.15f;
        float step=moving ? side*.072f*std::sin(time*18.f) : 0;
        for (int sign : {-1,1}) {
            float foot=y+side*.21f+sign*step;
            oval(x+sign*stance,foot,side*.127f,side*.113f,base);
            oval(x+sign*stance,foot-side*.025f,side*.102f,side*.078f,tint(shell,.73f));
            oval(x+sign*.314f*side,y+.055f*side-sign*step,side*.09f,side*.107f,tint(shell,.74f));
        }
        oval(x,y-side*.04f,side*.31f,side*.26f,tint(shell,.72f));
        float dx = facing == Left ? -side*.08f : facing == Right ? side*.08f : 0;
        oval(x,y-side*.17f,side*.37f,side*.32f,base);
        oval(x,y-side*.19f,side*.34f,side*.30f,tint(shell,.65f));
        oval(x,y-side*.23f,side*.33f,side*.26f,shell);
        oval(x-side*.10f,y-side*.39f,side*.11f,side*.038f,alpha(ink,170));
        if (design % 2 == 0) {
            line(x+side*.08f,y-side*.39f,x+side*.13f,y-side*.59f,ink);
            oval(x+side*.14f,y-side*.59f,side*.055f,side*.053f,gold);
        } else {
            rect(x-side*.24f,y-side*.52f,side*.14f,side*.22f,tint(shell,.76f));
            rect(x+side*.10f,y-side*.52f,side*.14f,side*.22f,tint(shell,.76f));
        }
        if (design >= 4) rect(x-side*.34f,y-side*.08f,side*.68f,side*.08f,tint(shell,.58f));
        oval(x+dx,y-side*.157f,side*.265f,side*.16f,tint(shell,.47f));
        oval(x+dx,y-side*.17f,side*.25f,side*.145f,base);
        oval(x+dx,y-side*.235f,side*.176f,side*.044f,{37,57,66,255});
        for (int sign : {-1,1})
            rect(x+dx+sign*side*.084f-side*.023f,y-side*.22f,side*.061f,side*.121f,{255,243,191,255});
    }
    void tile(float x, float y, float size, Tile t, int tx, int ty) {
        materials.draw(renderer,t==Wall?2:t==Crate?3:(tx+ty)%2,x+inset,y,size);
        if (isTunnel(t)) {
            auto tunnel = paints[(t-TunnelA)%paints.size()];
            rect(x+1,y+1,size-2,size-2,tint(tunnel,.22f));
            outline(x+2,y+2,size-4,size-4,tint(tunnel,.70f));
            oval(x+size*.5f,y+size*.51f,size*.43f,size*.41f,tint(tunnel,.50f));
            for (int j=0;j<8;++j) {
                float angle=static_cast<float>((prefs.calm?0:time)*1.9)+j*.7854f;
                oval(x+size*(.5f+.38f*std::cos(angle)),y+size*(.51f+.36f*std::sin(angle)),size*.04f,size*.04f,tunnel);
            }
            oval(x+size*.5f,y+size*.51f,size*.32f,size*.29f,base);
            centered(x+size*.5f,y+size*.245f,std::string(1,static_cast<char>('A'+t-TunnelA)),size*.40f,tunnel,true);
        } else if (t >= ExtraBomb) {
            itemIcon(x+size*.12f,y+size*.12f,size*.76f,t);
        }
    }
    void itemIcon(float x, float y, float side, Tile item) {
        SDL_Color hue = paints[item-ExtraBomb];
        auto box = [&](float l,float t,float w,float h,SDL_Color c) {
            rect(x+l*side,y+t*side,w*side,h*side,c);
        };
        auto segment = [&](float l,float t,float r,float b,SDL_Color c) {
            line(x+l*side,y+t*side,x+r*side,y+b*side,c);
        };
        box(0,0,1,1,base);
        outline(x,y,side,side,hue);
        switch (item) {
        case ExtraBomb:
            oval(x+.40f*side,y+.61f*side,.23f*side,.22f*side,hue);
            segment(.44f,.42f,.53f,.22f,hue);
            box(.64f,.27f,.25f,.075f,ink);
            box(.73f,.18f,.075f,.25f,ink);
            break;
        case Speed:
            box(.23f,.22f,.28f,.42f,hue);
            box(.31f,.52f,.37f,.20f,hue);
            oval(x+.69f*side,y+.62f*side,.14f*side,.10f,hue);
            box(.21f,.74f,.62f,.08f,ink);
            break;
        case Range:
            box(.19f,.44f,.62f,.12f,hue);
            box(.44f,.20f,.12f,.60f,hue);
            box(.40f,.40f,.20f,.20f,ink);
            break;
        case Kick:
            oval(x+.32f*side,y+.53f*side,.19f*side,.19f*side,hue);
            segment(.34f,.36f,.42f,.21f,ink);
            box(.53f,.47f,.29f,.10f,ink);
            for (float dy : {-.035f,0.f,.035f}) {
                segment(.66f,.32f+dy,.86f,.52f+dy,ink);
                segment(.66f,.72f+dy,.86f,.52f+dy,ink);
            }
            break;
        case Vault:
            box(.31f,.52f,.38f,.34f,hue);
            segment(.31f,.52f,.69f,.86f,base);
            segment(.31f,.86f,.69f,.52f,base);
            for (int i=0;i<13;++i) {
                float t=i/12.f;
                oval(x+(.13f+.74f*t)*side,y+(.5f-1.08f*t*(1-t))*side,.035f*side,.035f*side,ink);
            }
            oval(x+.5f*side,y+.23f*side,.125f*side,.125f*side,hue);
            break;
        case Gas:
            for (float dx : {-.19f,0.f,.19f})
                oval(x+(.5f+dx)*side,y+(.44f+std::abs(dx))*side,.20f*side,.19f*side,mint);
            centered(x+.5f*side,y+.28f*side,"G",side*.40f,base,true);
            break;
        case Remote:
            box(.27f,.35f,.46f,.48f,hue);
            box(.34f,.18f,.08f,.18f,hue);
            oval(x+.50f*side,y+.51f*side,.10f*side,.095f*side,base);
            box(.41f,.68f,.18f,.055f,base);
            break;
        default: break;
        }
    }
    void charge(float x, float y, float size, int fuse, int duration=150) {
        if (fuse < 55 && !prefs.calm) {
            float pulse=.5f+.5f*std::cos(fuse*.55f);
            oval(x,y,size*(.40f+.08f*pulse),size*.42f,alpha(red,static_cast<int>(60+90*pulse)));
        }
        oval(x,y+size*.16f,size*.36f,size*.14f,alpha(base,190));
        oval(x,y,size*.31f,size*.30f,{11,19,23,255});
        oval(x,y-size*.035f,size*.25f,size*.22f,{63,76,80,255});
        oval(x-size*.08f,y-size*.14f,size*.094f,size*.043f,alpha(ink,120));
        rect(x-size*.19f,y-size*.035f,size*.38f,size*.10f,base);
        rect(x-size*.18f,y-size*.02f,size*.36f*std::clamp(float(fuse)/duration,0.f,1.f),size*.07f,fuse<55?red:gold);
        line(x+size*.13f,y-size*.23f,x+size*.25f,y-size*.34f,ink);
        oval(x+size*.25f,y-size*.34f,size*.055f,size*.052f,gold);
    }
    void fire(float x, float y, float size, int life, uint8_t links, int distance) {
        float age=28.0f-life;
        float heat=std::clamp(life/8.0f,0.0f,1.0f);
        float front=std::clamp((age+1-distance*.85f)*.65f,0.0f,1.0f);
        float cx=x+size*.5f, cy=y+size*.5f;
        auto beam=[&](float thickness,SDL_Color color) {
            float half=size*thickness*.5f;
            float left=links&West ? x : cx-half;
            float right=links&East ? x+size+.5f : cx+half;
            float top=links&North ? y : cy-half;
            float bottom=links&South ? y+size+.5f : cy+half;
            if (links&(West|East)) rect(left,cy-half,right-left,half*2,color);
            if (links&(North|South)) rect(cx-half,top,half*2,bottom-top,color);
            if (!links) oval(cx,cy,half,half,color);
        };
        // The entire dangerous path lights up immediately, then the hot core travels outward.
        beam(.83f,alpha({255,76,15,255},int(85+65*heat)));
        beam(.34f+.25f*heat,{245,85,18,255});
        if (front<=0) return;
        float width=front*heat*(.40f+.035f*std::sin(age*.9f));
        beam(width,{255,176,35,255});
        beam(width*.49f,{255,247,170,255});
        if (distance==0) oval(cx,cy,size*width*.85f,size*width*.85f,{255,250,195,255});
        if (prefs.calm) return;
        for (int i=0;i<4;++i) {
            float angle=distance*2.7f+i*1.57f+age*.04f;
            float radius=size*(.22f+.009f*age);
            rect(cx+std::cos(angle)*radius,cy+std::sin(angle)*radius,2,2,alpha(gold,int(235*heat)));
        }
    }
    void shatter(const Elimination& death, float x, float y, float side) {
        float t=static_cast<float>((time-death.start)/deathDuration);
        SDL_Color hue=paints[death.fighter.avatar];
        if (prefs.calm) {
            if (t<.55f) pilot(x,y,side*(1-t),death.fighter.avatar,Down,false);
            oval(x,y,side*.32f,side*.1f,alpha(hue,int(180*(1-t))));
            return;
        }
        if (t<.27f) {
            float rise=std::sin(t*8.0f);
            pilot(x,y-side*.56f*rise,side*(.88f+.23f*rise),death.fighter.avatar,Down,false);
            oval(x,y-side*.66f*rise,side*.41f,side*.43f,alpha(ink,static_cast<int>(185*(1-t*3))));
        }
        if (t<.14f) return;
        float age=(t-.14f)/.86f;
        float ring=side*(.25f+1.5f*age);
        for (int i=0;i<32;++i) {
            float angle=i*.19635f;
            float dx=std::cos(angle), dy=std::sin(angle);
            line(x+ring*dx,y+ring*dy,x+(ring+3)*dx,y+(ring+3)*dy,alpha(hue,int(210*(1-age))));
        }
        for (int i=0;i<17;++i) {
            float angle=death.fighter.id*.31f+i*2.4f;
            float speed=side*(1.1f+.24f*(i%5));
            float px=x+std::cos(angle)*speed*age;
            float py=y+side*(-.55f+2.6f*age*age)+std::sin(angle)*speed*age-side*age;
            float r=side*(i%3==0?.14f:.072f)*(1-age);
            SDL_Color c=alpha(i%3==0?hue:i%2?gold:ink,int(255*(1-age*age)));
            rect(px-r,py-r,2*r,2*r,c);
        }
    }

    void trackRound(const Arena& a, bool fresh) {
        if (fresh) {
            roundStarted=time;
            eliminations.clear();
            livingIds.clear();
            watchAfter=showResultAt=0;
            lastDeathSound=-10;
            resultPlayed=false;
            resetFocus();
        }
        std::erase_if(eliminations,[&](const Elimination& e){return time-e.start>=deathDuration;});
        if (a.tiles.empty()) return;
        if (fresh && !a.finished) audio.setMusic(Audio::MusicMode::Round);
        int otherDeaths=0;
        float panSum=0;
        for (const Fighter& f : a.fighters) {
            if (f.alive || std::ranges::find(livingIds,f.id)==livingIds.end()) continue;
            eliminations.push_back({f,time});
            showResultAt=time+deathDuration;
            if (f.id==session.localId()) {
                watchAfter=showResultAt;
                pickupUntil=0;
                audio.play(Death);
                lastDeathSound=time;
            } else {
                ++otherDeaths;
                panSum+=float(f.x)/(a.width*tileUnits)-.5f;
            }
        }
        // One cue per burst, with the local player's elimination taking priority.
        if (otherDeaths && time-lastDeathSound>=.12) {
            audio.play(Death,.8f,panSum/otherDeaths);
            lastDeathSound=time;
        }
        livingIds.clear();
        for (const Fighter& f : a.fighters) if (f.alive) livingIds.push_back(f.id);
        if (a.finished && !resultPlayed && time>=showResultAt) {
            resultPlayed=true;
            selectOwnScorePage(a);
            audio.setMusic(Audio::MusicMode::Result);
            if (!options) resetFocus();
        }
    }
    Direction direction() const {
        if (options || !(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS)) return Idle;
        const auto* keys = SDL_GetKeyboardState(nullptr);
        return directionFor(keys[prefs.keys[3]]-keys[prefs.keys[2]],keys[prefs.keys[1]]-keys[prefs.keys[0]]);
    }
    static float ease(double seconds, double duration) {
        float t=std::clamp(float(seconds/duration),0.f,1.f);
        return t*t*(3-2*t);
    }
    void keyArt(Uint8 opacity) {
        float w=std::min(canvasWidth,1390);
        SDL_FRect bounds{(canvasWidth-w)*.5f,0,w,H};
        SDL_SetTextureAlphaMod(art,opacity);
        SDL_RenderCopyF(renderer,art,nullptr,&bounds);
    }
    void backdrop() {
        color(base); SDL_RenderClear(renderer);
        if (!art || page==Page::Match) return;
        keyArt(255);
        if (page!=Page::Welcome) rect(-inset,0,canvasWidth,H,{5,17,26,226});
        else {
            for (int j=0;j<52;++j)
                rect(520+j*4,0,4,H,{4,15,22,Uint8(j*3)});
            rect(728,0,canvasWidth-728-inset,H,{4,15,22,156});
        }
    }
    void card(float x,float y,float w,float h) {
        rect(x,y+6,w,h,{3,10,16,128});
        rect(x,y,w,h,alpha(surface,245));
        outline(x,y,w,h,edge);
        rect(x,y,44,2,gold);
    }
    void background() {
        backdrop();
        if (page==Page::Match) return;
        if (page!=Page::Welcome) {
            rect(-inset,0,canvasWidth,74,alpha(base,224));
            line(-inset,73,W+inset,73,edge);
            charge(51,36,39,100);
            text(79,20,"QBOMBER",24,ink,true);
            line(225,23,225,51,edge);
            text(246,24,page==Page::Lobby?"Lobby":page==Page::Browse?"LAN-Suche":
                page==Page::Practice?"Training":"Spiel erstellen",18,mint,true);
        }
        if (page==Page::Welcome && backButton(864,20,136,"Beenden",40)) requestQuit();
        if (button(1015,20,153,"Einstellungen",false,true,39)) openOptions();
        if (page==Page::Welcome) return;
        rect(-inset,702,canvasWidth,58,alpha(base,237));
        line(-inset,702,W+inset,702,edge);
        auto hint=[&](float x,std::string_view key,std::string_view label) {
            rect(x,714,62,32,panel);
            outline(x,714,62,32,edge);
            centered(x+31,719,key,16,ink,true);
            text(x+74,719,label,16,muted,true);
        };
        hint(32,"Tab","Auswahl");
        if (page==Page::Practice) hint(206,"R","Neustart");
        else hint(206,"Enter","OK");
        hint(1015,"Esc","Zurück");
    }
    void route(Page next) {
        if (page==Page::Practice) audio.stopFanfare();
        if (page==Page::Welcome && next!=Page::Welcome) homeFocus=focus;
        resetFocus();
        page=next; offset=0; group=0; pageSince=time;
        if (next==Page::Welcome && homeFocus) setFocus(homeFocus);
        else if (next==Page::Welcome || next==Page::Browse) {
            keyboardFocus=true; SDL_StartTextInput();
        }
    }
    void openBrowse() {
        session.leave();
        session.scan(true);
        route(Page::Browse);
    }
    void startPractice() {
        audio.stopFanfare();
        practice.start(1,{{1,"Du",uint8_t(prefs.avatar)},{2,"Ziel"}},12);
        auto& a=practice.arena;
        std::ranges::fill(a.tiles,Wall);
        for (int y=1;y<8;++y) for (int x=1;x<10;++x)
            if (x%2 || y%2) a.put({x,y},Floor);
        for (Cell c : {Cell{3,1},{5,2},{7,3},{9,4},{3,6},{7,7}}) a.put(c,Crate);
        a.put({1,7},TunnelA); a.put({9,1},TunnelA);
        a.put({3,5},Kick); a.put({5,5},Vault); a.put({7,5},Speed);
        a.put({1,3},ExtraBomb); a.put({9,7},Range); a.put({5,7},Gas);
        a.fighters.front().remote=true;
        practiceTime=respawnAt=0;
        practiceBomb=practiceRemote=false;
    }
    void training() {
        if (backButton(32,94,123,"Zurück",40)) { route(Page::Welcome); return; }
        auto& a=practice.arena;
        auto& f=a.fighters.front();
        if (!options) {
            if (a.finished) {
                if (!respawnAt) { respawnAt=time+1.5; if (!f.alive) audio.play(Death); }
                if (time>=respawnAt) { startPractice(); return; }
            } else {
                practiceTime+=std::min(.1,frameDelta)*tickRate;
                practiceBomb|=bombPressed; practiceRemote|=remotePressed;
                while (practiceTime>=1) {
                    auto placed=a.planted, exploded=a.exploded;
                    auto pickups=f.pickupSerial;
                    practice.step({{direction(),practiceBomb,practiceRemote}});
                    practiceBomb=practiceRemote=false;
                    if (a.planted!=placed) audio.play(!a.bombs.empty() && a.bombs.back().gas ? Fanfare : Place);
                    if (a.exploded!=exploded) audio.play(Blast);
                    if (f.pickupSerial!=pickups) audio.play(Pickup);
                    --practiceTime;
                }
            }
        }
        constexpr float cell=49, left=53, top=176;
        card(32,155,581,521);
        for (int y=0;y<9;++y) for (int x=0;x<11;++x)
            tile(left+x*cell,top+y*cell,cell,a.at({x,y}),x,y);
        for (auto& b:a.bombs) drawBomb(b,left,top,cell);
        for (auto& b:a.flames) fire(left+b.cell.x*cell,top+b.cell.y*cell,cell,b.life,b.links,b.distance);
        if (f.alive) pilot(left+position(f).x*cell,top+position(f).y*cell,cell*.91f,f.avatar,f.facing,true,f.moving);
        else shatter({f,respawnAt?respawnAt-1.5:time},left+position(f).x*cell,top+position(f).y*cell,cell);
        if (f.alive) {
            Tile item=f.pickupSerial?Tile(f.pickup):Remote;
            itemIcon(55,628,32,item);
            text(99,632,itemNames[item-ExtraBomb],17,mint,true);
        }
        text(654,102,"Steuerung",32,ink,true);
        keyboard(656,166);
        text(654,318,"Gegenstände",26,ink,true);
        for (int i=0;i<7;++i) {
            float x=656+(i%2)*265, y=364+(i/2)*65;
            itemIcon(x,y,44,Tile(ExtraBomb+i));
            text(x+59,y+10,itemNames[i],18,ink,true);
        }
        pendingDefault=true;
        if (button(894,634,270,"Neu starten",true,true,43)) startPractice();
    }
    void welcome() {
        constexpr float left=694,w=462;
        if (title.image) {
            auto part=[&](int start,int end,SDL_Color color) {
                SDL_Rect src{start,0,end-start,titleHeight};
                SDL_FRect dst{left+inset-3+start*.25f,140,(end-start)*.25f,titleHeight*.25f};
                SDL_SetTextureColorMod(title.image,color.r,color.g,color.b);
                SDL_RenderCopyF(renderer,title.image,&src,&dst);
            };
            part(0,titleSplit,mint);
            part(titleSplit,titleWidth,ink);
        } else centered(left+w/2,120,"QBOMBER",82,ink,true);
        text(left,257,"Nickname",18,ink,true);
        field(left,288,w,prefs.name,"");
        bool named=prefs.name.find_first_not_of(' ')!=std::string::npos;
        bool confirmName=enter && named && !options;
#ifdef __EMSCRIPTEN__
        bool connecting=session.state()==ScreenState::Connecting;
        if (button(left,370,w,connecting?"Verbinde ...":"LAN-Spiel beitreten",true,named && !connecting,55)) {
            local=false;
            session.join("",prefs.name,uint8_t(prefs.avatar));
            return;
        }
        if (confirmName && !connecting) setFocus(controls.back());
        if (!session.error().empty()) text(left,645,session.error(),16,red,false,w);
        if (button(left,440,w,"Lokal gegen Bots",false,named,49)) {
            local=true;
            if (session.local(prefs.name,uint8_t(prefs.avatar))) route(Page::Lobby);
            return;
        }
#else
        if (button(left,370,w,"Lokal gegen Bots",true,named,55)) {
            prefs.save(); local=true; lobbyLimit=64;
            if (session.local(prefs.name,uint8_t(prefs.avatar),lobbyLimit)) route(Page::Lobby);
            return;
        }
        if (confirmName) {
            prefs.save();
            setFocus(controls.back());
        }
        if (button(left,440,w,"LAN-Spiel hosten",false,named,49)) {
            prefs.save(); local=false; route(Page::Setup); return;
        }
        if (button(left,504,w,"LAN-Spiel beitreten",false,named,49)) {
            prefs.save(); openBrowse(); return;
        }
#endif
        if (button(left,586,w,"Training",false,true,45)) {
            route(Page::Practice); startPractice(); return;
        }
    }
    void setup() {
        if (backButton(32,96,116,"Zurück")) { route(Page::Welcome); return; }
        text(256,154,"LAN-Spiel hosten",45,ink,true);
        text(256,221,"Dein Spiel erscheint automatisch in der LAN-Suche.",22,muted);
        card(256,277,688,234);
        text(281,298,"Maximale Figuren pro Runde",22,ink,true);
        constexpr std::array limits{8,16,32,64};
        for (size_t i = 0; i < limits.size(); ++i)
            if (button(280+157.0f*i,351,144,std::to_string(limits[i]),lobbyLimit==limits[i])) lobbyLimit=limits[i];
        text(282,421,"Die Anzahl der Bots stellst du in der Lobby ein.",19,muted);
        pendingDefault=true;
        if (button(596,537,348,"Lobby öffnen",true,true,54) || (enter && !options)) {
            if (session.host(prefs.name, static_cast<uint8_t>(prefs.avatar), lobbyLimit)) {
                hostAddresses = session.addresses();
#ifndef __EMSCRIPTEN__
                webPort=web.start(appPath());
#endif
                route(Page::Lobby);
            }
        }
        if (!session.error().empty()) text(257,607,session.error(),18,red,false,690);
    }
    void browse() {
        if (backButton(32,96,116,"Zurück")) { session.leave(); route(Page::Welcome); return; }
        text(32,155,"LAN-Spiele",45,ink,true);
        text(34,215,"Spiele im selben Netzwerk erscheinen automatisch.",20,muted);
        card(32,272,731,366);
        group=1;
        text(52,288,"Host",16,muted,true);
        text(342,288,"Besetzung",16,muted,true);
        text(504,288,"Status",16,muted,true);
        const auto& games = session.games();
        if (games.empty()) {
            text(52,341,"Suche nach Spielen"+std::string(prefs.calm?3:1+int(time*2)%3,'.'),22,ink,true);
            text(52,376,"Du kannst auch direkt per IP beitreten.",18,muted);
        }
        int first = std::clamp(offset, 0, std::max(0,static_cast<int>(games.size())-5));
        for (int i = first; i < static_cast<int>(games.size()) && i < first+5; ++i) {
            Listing found = games[i];
            float y = 327 + (i-first)*56;
            rect(45,y,704,50,panel);
            text(55,y+4,found.name,18,ink,true,275);
            text(55,y+27,found.address,13,muted);
            std::string count = std::to_string(found.humans) + " / " + std::to_string(found.limit);
            int bots = botCount(found.target,found.humans);
            if (bots) count += " + " + std::to_string(bots) + " Bots";
            text(343,y+13,count,15,muted,true,155);
            std::string status = !found.compatible ? "Andere Version" : found.inProgress ? "Läuft" :
                found.humans >= found.limit ? "Voll" : "Offen";
            text(505,y+13,status,15,found.compatible ? mint : gold);
            if (button(639,y+7,98,"Beitreten",false,found.compatible && found.humans<found.limit,35)) {
                join(found.address);
                return;
            }
        }
        group=2;
        card(791,272,377,366);
        text(811,291,"Direkt beitreten",28,ink,true);
        text(812,344,"IP-Adresse des Hosts",17,muted,true);
        field(812,373,335,address,"192.168.1.25");
        if (session.error().empty()) text(812,450,"Strg + V   Adresse einfügen",16,muted);
        if (button(812,565,335,session.state()==ScreenState::Connecting ? "Verbindung wird aufgebaut ..." : "Verbinden",
                   true,!address.empty() && session.state()!=ScreenState::Connecting,48) ||
            (enter && !address.empty() && session.state()!=ScreenState::Connecting && !options)) {
            join(address);
        }
        if (!session.error().empty()) {
            text(812,475,session.error(),16,red,false,335);
            if (width(session.error(),16)>335) {
                size_t split = session.error().find(' ',32);
                if (split != std::string::npos) {
                    rect(811,469,336,66,surface);
                    text(812,475,std::string_view(session.error()).substr(0,split),16,red);
                    text(812,497,std::string_view(session.error()).substr(split+1),16,red,false,335);
                }
            }
        }
    }
    void join(const std::string& value) {
        std::string destination = value;
        if (session.join(destination,prefs.name,static_cast<uint8_t>(prefs.avatar))) {
            address = destination;
            keyboardFocus = false;
            SDL_StopTextInput();
        } else {
            session.scan(true);
        }
    }
    void stat(float x, float y, std::string_view label, std::string value, SDL_Color c = ink) {
        text(x,y,label,14,muted,true);
        text(x,y+21,value,26,c,true);
    }
    void lobby() {
        if (backButton(32,96,180,"Lobby verlassen")) { session.leave(); route(Page::Welcome); return; }
        text(32,156,local ? "Lokal gegen Bots" : "LAN-Lobby",44,ink,true);
        const auto& members = session.members();
        int humans = static_cast<int>(members.size());
        int bots = botCount(session.target(),humans);
        auto self = std::ranges::find(members,session.localId(),&Member::id);
        stat(35,224,"MENSCHEN",std::to_string(humans),mint);
        stat(212,224,"BOTS",std::to_string(bots),gold);
        stat(338,224,"FIGUREN PRO RUNDE",std::to_string(humans+bots)+" / "+std::to_string(session.limit()));
        card(32,293,651,session.hosting()?276:390);
        group=1;
        text(50,311,"Spieler",24,ink,true);
        int rows=session.hosting()?4:5;
        int perPage=rows*2;
        int pageCount = std::max(1,(humans+bots+perPage-1)/perPage);
        offset = std::clamp(offset,0,pageCount-1);
        if (pageCount > 1) {
            if (button(513,309,39,"<",false,offset>0,31)) --offset;
            text(563,314,std::to_string(offset+1)+"/"+std::to_string(pageCount),15,muted);
            if (button(625,309,39,">",false,offset+1<pageCount,31)) ++offset;
        }
        for (int i=offset*perPage;i<std::min(humans+bots,(offset+1)*perPage);++i) {
            bool bot = i >= humans;
            Member m = bot ? Member{0,"Bot "+std::to_string(i-humans+1),static_cast<uint8_t>(i%8),true,true} : members[i];
            int row = i - offset*perPage;
            float x = 49+(row/rows)*316, y = 349+(row%rows)*(session.hosting()?52:61);
            bool mine = !bot && m.id == session.localId();
            rect(x,y,300,46,mine?tint(panel,1.26f):panel);
            if (mine) rect(x,y,3,46,mint);
            pilot(x+26,y+28,28,m.avatar,Down,false);
            text(x+52,y+13,shortLabel(m.name,17,145),17,ink,true,145);
            text(x+205,y+15,bot?"Bot":mine?"Du":i==0?"Host":m.ready?"Bereit":"Wartet",15,bot?gold:m.ready?mint:muted,true);
        }

        if (session.hosting()) {
            card(32,581,651,102);
            text(50,594,"Spieloptionen",21,ink,true);
            auto& rules=prefs.rules;
            if (button(50,628,268,"     Loot beim Tod verteilen",false,true,38)) {
                rules.dropLoot=!rules.dropLoot;
                prefs.save();
            }
            outline(61,637,20,20,mint);
            if (rules.dropLoot) {
                for (int i=0;i<3;++i) {
                    line(64,646+i,69,651+i,mint);
                    line(69,651+i,78,640+i,mint);
                }
            }
            text(344,636,"Tunnel pro Spieler",17,ink,true);
            if (button(504,628,38,"-",false,rules.tunnelPercent>0,38)) {
                rules.tunnelPercent-=5;
                prefs.save();
            }
            if (button(626,628,38,"+",false,rules.tunnelPercent<25,38)) {
                rules.tunnelPercent+=5;
                prefs.save();
            }
            centered(584,635,std::to_string(rules.tunnelPercent)+" %",18,mint,true);
            int pairs=((humans+bots)*rules.tunnelPercent+99)/100;
            text(344,598,std::to_string(pairs)+(pairs==1?" Tunnelpaar":" Tunnelpaare"),16,muted,true);
        }

        group=2;
        card(708,293,460,390);
        text(727,307,"Figur wählen",22,ink,true);
        int selected = self != members.end() ? self->avatar : prefs.avatar;
        for (int i=0;i<8;++i) {
            float x=730+i*53.5f;
            rect(x,349,48,53,panel);
            if (selected==i) rect(x+11,397,26,3,mint);
            if (selected==i || hovered(x,349,48,53)) outline(x,349,48,53,selected==i?mint:edge);
            pilot(x+24,381,36,static_cast<uint8_t>(i),Down,false);
            if (pressed(x,349,48,53)) {
                prefs.avatar=i; prefs.save(); session.avatar(static_cast<uint8_t>(i));
            }
        }
        text(727,412,"Ausgewählt  ·  "+std::string(avatars[selected]),16,mint,true);
        if (session.hosting()) {
            text(727,442,"Gesamtzahl mit Bots",18,ink,true);
            int target = session.target();
            const auto difficulty = static_cast<size_t>(session.difficulty());
            if (button(729,471,42,"-",false,target>(local?2:0),34)) session.setTarget(target<=2?0:target-1);
            centered(938,475,target?std::to_string(target):"Aus",20,target?gold:muted,true);
            if (!session.canStart()) pendingDefault=true;
            if (button(1105,471,42,"+",false,target<session.limit(),34)) session.setTarget(target?target+1:2);
            constexpr std::array presets{4,8,16,32,64};
            for (size_t i=0;i<presets.size();++i) {
                int value=presets[i];
                if (button(729+85.0f*i,512,78,std::to_string(value),value==target,value<=session.limit(),28))
                    session.setTarget(value);
            }
            text(729,556,"Bot-Stufe",17,muted,true);
            for (size_t i=0;i<botLevels.size();++i)
                if (button(827+107.0f*i,549,103,botLevels[i],i==difficulty,target>0,34))
                    session.setDifficulty(static_cast<Difficulty>(i));
#ifndef __EMSCRIPTEN__
            if (!local && !hostAddresses.empty()) {
                auto hostAddr = hostAddresses.front();
                text(754,111,hostAddr,16,mint,true,265);
                if (button(1007,103,145,"IP kopieren",false,true,29)) {
                    flash(SDL_SetClipboardText(hostAddr.c_str())==0?"IP-Adresse kopiert.":"Kopieren fehlgeschlagen.");
                }
            }
            if (!local && webPort && !hostAddresses.empty()) {
                auto url="http://"+hostAddresses.front()+":"+std::to_string(webPort);
                text(754,158,url,17,mint,true,250);
                if (button(1007,151,145,"Link kopieren",false,true,32)) {
                    flash(SDL_SetClipboardText(url.c_str())==0?"Link kopiert.":"Kopieren fehlgeschlagen.");
                }
            } else if (!local) text(754,158,"Webseite nicht verfügbar",16,gold);
#endif
            if (!session.canStart()) text(729,585,humans<2 && !target?"Warte auf Mitspieler oder füge Bots hinzu.":"Warte auf die Bereitschaft der Mitspieler.",15,gold,true);
            pendingDefault=session.canStart();
            if (button(729,611,418,"Runde starten",true,session.canStart(),47) ||
                (enter && !options && session.canStart())) session.start(prefs.rules);
            if (!session.error().empty()) text(33,682,session.error(),15,gold,false,645);
        } else {
            bool ready = self != members.end() && self->ready;
            text(729,471,"Der Host startet die Runde.",18,muted);
            if (session.target() > 0) text(729,521,"Bot-Stufe: "+std::string(botLevels[static_cast<size_t>(session.difficulty())]),18,ink);
            pendingDefault=true;
            if (button(729,611,418,ready?"Bereitschaft zurücknehmen":"Bereit",true,true,47) || (enter && !options))
                session.ready();
        }
    }
    double frameDelta{}, fpsWindow{};
    int frames{}, fps{};
    const Member* participant(uint32_t id) const {
        const auto& people = session.roundMembers();
        auto iter = std::ranges::find(people,id,&Member::id);
        return iter == people.end() ? nullptr : &*iter;
    }
    SDL_FPoint position(const Fighter& f) const {
        return {static_cast<float>(f.x)/tileUnits,static_cast<float>(f.y)/tileUnits};
    }
    static constexpr int rowsPerPage = 16;
    int scorePage{};
    bool scoresVisible() const {
        return page==Page::Match && !options &&
               (resultPlayed || SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_TAB]);
    }
    void selectOwnScorePage(const Arena& a) {
        auto me=std::ranges::find(a.fighters,session.localId(),&Fighter::id);
        scorePage=me==a.fighters.end() ? 0 : static_cast<int>(me-a.fighters.begin())/rowsPerPage;
    }
    void scoreboard(const Arena& a) {
        const int count=static_cast<int>(a.fighters.size());
        const int pages=(count+rowsPerPage-1)/rowsPerPage;
        if (!pages) return;
        scorePage=std::clamp(scorePage,0,pages-1);
        int start=scorePage*rowsPerPage, end=std::min(start+rowsPerPage,count);
        constexpr int w=728, row=33;
        int h=132+row*std::min(count,rowsPerPage);
        float x=(canvasWidth-w)/2.0f, y=(H-h)/2.0f;
        rect(x,y,w,h,alpha(base,243));
        outline(x,y,w,h,edge);
        rect(x,y,5,45,mint);
        text(x+20,y+9,"Spielstand",23,ink,true);
        std::string info="Runde "+std::to_string(a.round)+"    /    "+std::to_string(count)+" Spieler";
        text(x+w-20-width(info,16,true),y+14,info,16,muted,true);
        rect(x,y+47,w,34,panel);
        text(x+20,y+53,"Spieler",16,muted,true);
        const std::array<float,4> col{x+362,x+467,x+567,x+670};
        constexpr std::array<std::string_view,4> labels{"Ping","Kills","Suizide","Siege"};
        for (size_t j=0;j<col.size();++j) centered(col[j],y+53,labels[j],16,muted,true);
        for (int i=start;i<end;++i) {
            const Fighter& f=a.fighters[i];
            const Member* m=participant(f.id);
            if (!m) continue;
            bool mine=f.id==session.localId();
            float top=y+83+(i-start)*row;
            if (mine) rect(x+1,top,w-2,row,alpha(mint,38));
            else if (i%2) rect(x+1,top,w-2,row,alpha(panel,145));
            auto color=mine ? mint : f.alive ? ink : muted;
            pilot(x+29,top+17,23,f.avatar,Down,mine);
            text(x+51,top+5,shortLabel(m->name,17,187),17,color,true,187);
            text(x+246,top+7,mine ? "DU" : m->bot ? "BOT" : i==0 ? "HOST" : "LAN",13,mine?mint:muted,true);
            if (!f.alive) centered(x+306,top+5,"x",17,red,true);
            std::string ping=m->bot ? "-" : i==0 ? "Host" :
                f.pingMs==UINT16_MAX ? "..." : std::to_string(f.pingMs)+" ms";
            centered(col[0],top+6,ping,16,muted);
            centered(col[1],top+5,std::to_string(f.score.kills),17,color,true);
            centered(col[2],top+5,std::to_string(f.score.suicides),17,color,true);
            centered(col[3],top+5,std::to_string(f.score.wins),17,f.score.wins?gold:color,true);
        }
        line(x+15,y+h-44,x+w-15,y+h-44,edge);
        text(x+20,y+h-33,"Gesamt seit Lobby-Start",15,muted);
        if (pages>1) text(x+358,y+h-33,"Bild auf / ab    ·    Seite "+std::to_string(scorePage+1)+" / "+std::to_string(pages),15,mint,true);
        else if (!resultPlayed) text(x+512,y+h-33,"Tab loslassen",15,mint,true);
    }
    void drawBomb(const Bomb& bomb,float x,float y,float tileSize) {
        float px=x+(bomb.cell.x+.5f)*tileSize, py=y+(bomb.cell.y+.54f)*tileSize;
        if (bomb.motion!=Idle) {
            Cell axis=adjacent({},bomb.motion);
            float t=float(bomb.phase)/bomb.duration();
            float shift=(t-(bomb.crossed()?1.f:0.f))*bomb.stride()*tileSize;
            px+=axis.x*shift;
            py+=axis.y*shift;
            if (bomb.jumping) {
                oval(px,py+tileSize*.2f,tileSize*.27f,tileSize*.1f,alpha(base,170));
                py-=4*t*(1-t)*tileSize*.85f;
            } else {
                for (int i=1;i<=3;++i) {
                    float trail=(.26f+i*.12f)*tileSize;
                    oval(px-axis.x*trail,py-axis.y*trail,tileSize*.08f,tileSize*.08f,alpha(mint,175-i*40));
                }
            }
        }
        if (bomb.gas) {
            float spread=std::clamp((gasTicks-bomb.fuse)/float(3*tickRate),0.f,1.f);
            for (int dy=-gasRadius;dy<=gasRadius;++dy)
                for (int dx=-gasRadius;dx<=gasRadius;++dx) {
                    float distance=std::sqrt(float(dx*dx+dy*dy));
                    if (distance>gasRadius) continue;
                    float fill=std::clamp(spread*(gasRadius+1)-distance,0.f,1.f);
                    if (fill<=0) continue;
                    float left=px+(dx-.5f)*tileSize, top=py+(dy-.54f)*tileSize;
                    rect(left,top,tileSize,tileSize,alpha(mint,int(fill*82)));
                    float drift=prefs.calm?0.f:.1f*std::sin(float(time)*3+dx+dy*3);
                    oval(left+tileSize*(.5f+drift),top+tileSize*.49f,tileSize*.39f*fill,tileSize*.34f*fill,alpha(mint,75));
                    outline(left,top,tileSize,tileSize,alpha(mint,int(fill*150)));
                }
        }
        charge(px,py,tileSize,bomb.fuse,bomb.longFuse?gasTicks:150);
        if (bomb.gas) centered(px,py-tileSize*.75f,std::to_string((bomb.fuse+tickRate-1)/tickRate),tileSize*.4f,ink,true);
    }
    void locatePlayer(float cx,float cy,float tileSize) {
        double age=time-roundStarted;
        if (age>=1.8) return;
        float progress=prefs.calm?1.f:ease(age,.86);
        float radius=tileSize*(.72f+3.4f*(1-progress));
        float opacity=1-ease(age-1.15,.65);
        // Keep the space above the pilot clear for the nickname.
        for (int quadrant=0;quadrant<4;++quadrant) {
            float angle=(quadrant+.5f)*1.57079633f;
            for (int stroke=-3;stroke<=3;++stroke) {
                SDL_FPoint arc[25];
                for (int i=0;i<25;++i) {
                    float a=angle+(i-12)*.042f;
                    arc[i]={cx+inset+(radius+stroke)*std::cos(a),cy+(radius+stroke)*std::sin(a)};
                }
                bool rim=std::abs(stroke)>1;
                color(alpha(rim?base:mint,int((rim?150:255)*opacity)));
                SDL_RenderDrawLinesF(renderer,arc,25);
            }
            float dx=std::cos(angle),dy=std::sin(angle);
            for (int j=0;j<10;++j) {
                float x=cx+dx*(radius+6+j),y=cy+dy*(radius+6+j);
                line(x-dy*j,y+dx*j,x+dy*j,y-dx*j,alpha(gold,int(255*opacity)));
            }
        }
    }
    void match() {
        const Arena& a = session.arena();
        const float screenCenter = canvasWidth/2.0f;
        constexpr int hud = 60;
        constexpr int footer=32;
        SDL_Rect arenaViewport{0,hud,canvasWidth,H-hud-footer};
        rect(0,hud,canvasWidth,arenaViewport.h,{8,21,30,255});
        line(0,H-footer,canvasWidth,H-footer,edge);
        auto ping=session.pingMs();
        std::string latency=session.hosting() ? "lokal" : ping ? std::to_string(*ping)+" ms" : "...";
        std::string performance=std::to_string(fps)+" FPS     Ping "+latency;
        text(canvasWidth-width(performance,15,true)-16,H-26,performance,15,muted,true);
        rect(0,0,canvasWidth,hud,base);
        line(0,hud-1,canvasWidth,hud-1,edge);
        if (!resultPlayed && canvasWidth>=1080) text(canvasWidth-267,18,"Tab  Spielstand",17,muted);
        if (!resultPlayed) text(canvasWidth-120,18,"Esc  Menü",17,muted);
        if (a.tiles.empty()) {
            text(16,H-27,"Arena wird geladen ...",16,muted,true);
            return;
        }
        int alive = static_cast<int>(std::ranges::count_if(a.fighters,[](const Fighter& f){return f.alive;}));
        if (!resultPlayed) text(20,18,std::to_string(alive)+" / "+std::to_string(a.fighters.size())+" aktiv",17,muted);
        if (!resultPlayed) {
            int seconds=std::clamp((roundTicks-a.tick+tickRate-1)/tickRate,0,roundTicks/tickRate);
            auto clockColor=seconds<=15 ? red : ink;
            centered(screenCenter,11,std::to_string(seconds/60)+":"+(seconds%60<10?"0":"")+std::to_string(seconds%60),29,clockColor,true);
            float left=std::clamp(1.f-float(a.tick)/roundTicks,0.f,1.f);
            rect(0,hud-2,canvasWidth*left,2,seconds<=15?red:mint);
        }

        float tileSize = a.width <= 19 ? std::floor(std::min(static_cast<float>(arenaViewport.w)/a.width,
            static_cast<float>(arenaViewport.h)/a.height)) : 45.0f;
        auto visible=session.displayedFighters();
        auto self=std::ranges::find(visible,session.localId(),&Fighter::id);
        const Fighter* own=self!=visible.end() ? &*self : nullptr;
        const Fighter* followed = own && (own->alive || time<watchAfter) ? own : nullptr;
        std::vector<const Fighter*> living;
        for (const Fighter& f : visible) if (f.alive) living.push_back(&f);
        if (!followed && !living.empty()) {
            spectator %= static_cast<int>(living.size());
            if (nextSpectator && !options) spectator = (spectator+1)%static_cast<int>(living.size());
            followed = living[spectator];
        }
        if (!resultPlayed && own && own->alive) {
            constexpr std::array<Tile,3> icons{ExtraBomb,Range,Speed};
            const std::array<int,3> values{own->capacity,own->range,own->speed+1};
            for (size_t i=0;i<icons.size();++i) {
                float left=135+70.0f*i;
                itemIcon(left,15,28,icons[i]);
                text(left+34,16,std::to_string(values[i]),20,ink,true);
            }
            float ability=screenCenter+52;
            if (own->remote) {
                itemIcon(ability,15,28,Remote);
                ability+=34;
                if (canvasWidth>=1130) {
                    keycap(ability,12,100,5);
                    ability+=108;
                }
            }
            if (own->kick) { itemIcon(ability,15,28,Kick); ability+=34; }
            if (own->vault) { itemIcon(ability,15,28,Vault); ability+=34; }
            if (own->gas) itemIcon(ability,15,28,Gas);
        } else if (followed && time>=watchAfter && !a.finished) {
            const Member* person = participant(followed->id);
            text(139,18,std::string("Leertaste: ")+(person?person->name:"Figur"),16,muted,false,screenCenter-195);
        }
        const SDL_FPoint focus = followed ? position(*followed) : SDL_FPoint{a.width/2.0f,a.height/2.0f};
        float x = (arenaViewport.w-a.width*tileSize)/2;
        float y = hud + (arenaViewport.h-a.height*tileSize)/2;
        if (a.width*tileSize > arenaViewport.w)
            x = -std::clamp(focus.x*tileSize-arenaViewport.w/2.0f,0.0f,a.width*tileSize-arenaViewport.w);
        if (a.height*tileSize > arenaViewport.h)
            y = hud-std::clamp(focus.y*tileSize-arenaViewport.h/2.0f,0.0f,a.height*tileSize-arenaViewport.h);
        SDL_RenderSetClipRect(renderer,&arenaViewport);
        if (x>8) {
            for (float end : {x,canvasWidth-x}) {
                int sign=end==x ? -1 : 1;
                float outer=end+sign*13;
                rect(std::min(end,outer),hud,13,arenaViewport.h,panel);
                line(outer,hud,outer,H-footer,edge);
                for (int k=0;k<8;++k) {
                    float top=hud+28+k*84;
                    rect(outer-sign*7-1,top,3,23,k%3==0?mint:edge);
                    for (int j=0;j<4;++j)
                        line(outer+sign*10,top+6*j,outer+sign*17,top+6*j+4,edge);
                }
            }
        }
        for (int ty=0;ty<a.height;++ty) for (int tx=0;tx<a.width;++tx) {
            float px=x+tx*tileSize, py=y+ty*tileSize;
            if (px+tileSize<0 || px>canvasWidth || py+tileSize<hud || py>H) continue;
            Tile t=a.tiles[ty*a.width+tx];
            tile(px,py,tileSize,t,tx,ty);
            if (t==Floor) {
                Tile above=a.at({tx,ty-1});
                if (above==Wall || above==Crate) rect(px,py,tileSize,tileSize*.105f,alpha(base,88));
            }
        }
        for (const Bomb& bomb : a.bombs) drawBomb(bomb,x,y,tileSize);
        // Show placement immediately. Flames, gas and sound wait for host confirmation.
        for (const Bomb& b : session.pendingBombs()) {
            float px=x+(b.cell.x+.5f)*tileSize, py=y+(b.cell.y+.54f)*tileSize;
            charge(px,py,tileSize,b.fuse,b.longFuse?gasTicks:150);
            outline(px-.38f*tileSize,py-.38f*tileSize,.76f*tileSize,.76f*tileSize,mint);
        }
        int elapsed=a.finished ? int(std::max(0.0,time-showResultAt+deathDuration)*tickRate) : 0;
        for (const Flame& flame : a.flames)
            if (flame.life>elapsed)
                fire(x+flame.cell.x*tileSize,y+flame.cell.y*tileSize,tileSize,flame.life-elapsed,flame.links,flame.distance);
        const bool hasPlayer=own!=nullptr, ownAlive=own && own->alive;
        std::ranges::sort(visible,{},&Fighter::y);
        for (const Fighter& f : visible) {
            if (!f.alive) continue;
            auto p = position(f);
            float px=x+p.x*tileSize,py=y+p.y*tileSize;
            if (px<-120 || px>canvasWidth+120 || py<0 || py>H+55) continue;
            bool mine=f.id==session.localId();
            pilot(px,py,tileSize*.96f,f.avatar,f.facing,mine,f.moving);
            const Member* m=participant(f.id);
            if (m && (mine || !m->bot || a.fighters.size()<=16)) {
                std::string label=shortLabel(m->name,13,105);
                float labelWidth=std::min(width(label,13,true),105.0f);
                float labelLeft=std::clamp(px-labelWidth/2,4.f,float(canvasWidth)-labelWidth-4);
                rect(labelLeft-3,py-tileSize*.91f,labelWidth+6,17,alpha(base,224));
                text(labelLeft,py-tileSize*.93f,label,13,mine?mint:ink,true,labelWidth);
            }
        }
        if (ownAlive && !a.finished)
            locatePlayer(x+focus.x*tileSize,y+focus.y*tileSize,tileSize);
        for (const Elimination& e : eliminations) {
            auto pos=position(e.fighter);
            shatter(e,x+pos.x*tileSize,y+pos.y*tileSize,tileSize);
        }
        SDL_RenderSetClipRect(renderer,nullptr);
        if (time>=noticeUntil && !a.finished && time>=watchAfter && !ownAlive) {
            text(16,H-28,hasPlayer ? "Ausgeschieden" : "Einstieg in der nächsten Runde",17,alpha(gold,225),true);
        } else if (time>=noticeUntil && !a.finished && time<pickupUntil && pickupIcon>=ExtraBomb) {
            float fade=std::min(1.0,(pickupUntil-time)*3);
            text(16,H-28,pickupMessage,17,alpha(mint,int(240*fade)),true,canvasWidth-240);
        }
        if (scoresVisible()) scoreboard(a);
        if (session.state()==ScreenState::Result && resultPlayed) result(a);
    }
    void result(const Arena& a) {
        const auto* winner = participant(a.winner);
        bool botsWon=false;
        bool peopleAlive=false;
        for (const Fighter& f : a.fighters) {
            const auto* player=participant(f.id);
            if (!f.alive || !player) continue;
            if (player->bot) botsWon=true;
            else peopleAlive=true;
        }
        botsWon &= !peopleAlive;
        std::string title = winner ? winner->name+" gewinnt" : botsWon ? "Die Bots gewinnen" : "Unentschieden";
        text(16,16,shortLabel(title,20,canvasWidth-390),20,alpha(botsWon?red:mint,235),true,canvasWidth-390);
        if (session.hosting()) {
            pendingDefault=true;
            if (button(canvasWidth-184,10,166,"Revanche",true,true,39) || (enter && !options)) {
                session.lobby();
                session.start(prefs.rules);
            }
            if (backButton(canvasWidth-345,10,150,"Zur Lobby",39)) session.lobby();
        } else {
            text(16,H-28,"Der Host wählt die nächste Runde.",16,muted);
        }
    }

    void setFullscreen(bool enabled) {
        if (SDL_SetWindowFullscreen(window,enabled ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)==0) {
            prefs.fullscreen=enabled;
        } else {
            prefs.fullscreen=(SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN_DESKTOP)!=0;
            flash("Anzeigemodus konnte nicht gewechselt werden.");
        }
    }

    void updateCanvas() {
        int w{},h{};
        SDL_GetRendererOutputSize(renderer,&w,&h);
        int minimum=page==Page::Match ? H : W;
        int wanted=h>0 ? std::max(minimum,int(std::lround(double(H)*w/h))) : W;
        inset=page==Page::Match ? 0 : (wanted-W)/2;
        if (wanted==canvasWidth) return;
        canvasWidth=wanted;
        SDL_RenderSetLogicalSize(renderer,canvasWidth,H);
    }

    void settings() {
        float mid = canvasWidth/2.0f-inset;
        float left=mid-270;
        rect(-inset,0,canvasWidth,H,alpha(base,prefs.calm?222:int(140+82*ease(time-modalSince,.13))));
        if (leaving) {
            card(mid-300,258,600,244);
            text(left,284,"Runde verlassen?",32,ink,true);
            text(left,347,local?"Du kehrst ins Hauptmenü zurück.":session.hosting()?"Damit endet das Spiel für alle Teilnehmer.":"Du verlässt das aktuelle Spiel.",19,muted);
            if (backButton(left,425,226,"Runde verlassen",46)) {
                session.leave(); closeOptions(); route(Page::Welcome); return;
            }
            pendingDefault=true;
            if (button(mid+30,425,239,"Weiterspielen",true,true,46)) closeOptions();
            return;
        }
        card(mid-300,61,600,638);
        pendingDefault=true;
        text(left,84,"Einstellungen",35,ink,true);
        text(left,671,"QBomber " QB_VERSION "     ·     Herausgeber   " QB_PUBLISHER,15,muted,true);
        if (button(mid+65,616,205,"Fertig",true,true,41,
                   page==Page::Match?ButtonStyle::Normal:ButtonStyle::Done)) { closeOptions(); return; }
        auto volume = [&](float y,std::string_view label,int& value) {
            text(left,y+8,label,20,ink,true);
            if (button(mid+2,y,42,"-",false,value>0,37)) value=std::max(0,value-10);
            centered(mid+104,y+6,std::to_string(value)+" %",19,mint,true);
            if (button(mid+166,y,42,"+",false,value<100,37)) value=std::min(100,value+10);
        };
        volume(146,"Hintergrundmusik",prefs.music);
        volume(191,"Soundeffekte",prefs.effects);
        text(left,250,"Vollbild · F11",20,ink,true);
        if (button(mid+107,242,101,prefs.fullscreen?"An":"Aus",false,true,37)) setFullscreen(!prefs.fullscreen);
        text(left,295,"Effekte reduzieren",20,ink,true);
        if (button(mid+107,287,101,prefs.calm?"An":"Aus",false,true,37)) prefs.calm=!prefs.calm;
        line(left,336,mid+270,336,edge);
        text(left,348,"Tastenbelegung",23,ink,true);
        keyboard(mid-244,402,true);
        if (button(left,555,251,"Zurücksetzen",false,true,39)) {prefs.keys=defaultKeys; bind=-1;}
        if (!audio.status().empty()) text(mid+1,573,audio.status(),15,gold,false,269);
        if (page==Page::Match) {
            bool toLobby=session.hosting() && session.state()==ScreenState::Result;
            if (!resultPlayed) text(mid+14,550,"Die Runde läuft weiter.",15,gold);
            if (backButton(left,616,217,toLobby?"Zur Lobby":"Runde verlassen",38)) {
                if (toLobby) { session.lobby(); closeOptions(); }
                else { leaving=true; resetFocus(); }
            }
        }
    }

    double modalSince{}, hoverSince{};
    std::optional<Control> hoverTarget;
    bool hoverSeen{};
    void openOptions() {
        returnFocus=focus; returnPage=page;
        resetFocus();
        options=true; modalSince=time;
    }
    void closeOptions() {
        resetFocus();
        bind=-1; options=leaving=false; prefs.save();
        if (returnPage==page) setFocus(returnFocus);
    }
    void requestQuit() {
        if (quitSince<0) quitSince=time;
    }
    void appendInput(std::string& value,std::string addition) {
        if (page==Page::Browse) std::erase_if(addition,[](char c){return c==' ' || c=='\r' || c=='\n';});
        if (addition.empty() || (page==Page::Browse && addition.find_first_not_of("0123456789.:")!=std::string::npos)) return;
        std::string result=selectAll?"":value;
        for (size_t i=0;i<addition.size();) {
            size_t begin=i;
            int g=glyph(addition,i);
            if (g=='?'-32 && addition[begin]!='?') continue;
            if (result.size()+i-begin>40) break;
            result.append(addition,begin,i-begin);
        }
        if (!result.empty()) { value=std::move(result); selectAll=false; }
    }

    void events() {
        activate=click=enter=escape=bombPressed=remotePressed=nextSpectator=false;
        int x{},y{}; SDL_GetMouseState(&x,&y);
        SDL_RenderWindowToLogical(renderer,x,y,&mx,&my); mx-=inset;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type==SDL_QUIT) requestQuit();
            if (event.type==SDL_KEYDOWN || event.type==SDL_MOUSEBUTTONDOWN) startup=std::max(startup,1.1);
            if (quitSince>=0) continue;
            if (event.type==SDL_MOUSEMOTION && (event.motion.xrel || event.motion.yrel)) mouseMode=true;
            if (event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT) {
                mouseMode=click=true; mx=static_cast<float>(event.button.x)-inset; my=static_cast<float>(event.button.y);
            }
            if (event.type==SDL_MOUSEWHEEL && scoresVisible()) scorePage-=event.wheel.y;
            if (event.type==SDL_MOUSEWHEEL && !options && (page==Page::Lobby || page==Page::Browse))
                offset=std::max(0,offset-event.wheel.y);
            auto* fieldValue = page==Page::Welcome ? &prefs.name : page==Page::Browse ? &address : nullptr;
            if (event.type==SDL_TEXTINPUT && fieldValue && keyboardFocus && !options) {
                appendInput(*fieldValue,event.text.text);
            }
            if (event.type!=SDL_KEYDOWN) continue;
            auto key=event.key.keysym.scancode;
            mouseMode=false;
            if (fieldValue && keyboardFocus && !options && (event.key.keysym.mod & KMOD_CTRL)) {
                if (key==SDL_SCANCODE_A) { selectAll=!fieldValue->empty(); continue; }
                if (key==SDL_SCANCODE_V) {
                    if (auto* content=SDL_GetClipboardText()) { appendInput(*fieldValue,content); SDL_free(content); }
                    continue;
                }
                if (key==SDL_SCANCODE_C && selectAll) { SDL_SetClipboardText(fieldValue->c_str()); continue; }
            }
            if (fieldValue && keyboardFocus && !options && selectAll && (key==SDL_SCANCODE_DELETE || key==SDL_SCANCODE_BACKSPACE)) {
                fieldValue->clear(); selectAll=false; continue;
            }
            if (key==SDL_SCANCODE_BACKSPACE && fieldValue && keyboardFocus && !options) {
                if (!fieldValue->empty()) {
                    size_t index=fieldValue->size()-1;
                    while (index>0 && (static_cast<unsigned char>((*fieldValue)[index]) & 0xc0)==0x80) --index;
                    fieldValue->resize(index);
                }
                continue;
            }
            if (event.key.repeat && (key<SDL_SCANCODE_RIGHT || key>SDL_SCANCODE_UP || bind>=0)) continue;
            if (key==SDL_SCANCODE_F11) {setFullscreen(!prefs.fullscreen); prefs.save(); audio.play(Confirm); continue;}
            if (options && bind>=0) {
                if (key==SDL_SCANCODE_ESCAPE) bind=-1;
                else if (key!=SDL_SCANCODE_UNKNOWN && key!=SDL_SCANCODE_TAB) {
                    auto duplicate=std::ranges::find(prefs.keys,key);
                    if (duplicate!=prefs.keys.end()) *duplicate=prefs.keys[bind];
                    prefs.keys[bind]=key; bind=-1;
                    audio.play(Confirm);
                }
                continue;
            }
            if (key==SDL_SCANCODE_ESCAPE) {
                mouseMode=activate=enter=click=false;
                if (!options && page==Page::Match && !(resultPlayed && session.hosting()))
                    openOptions();
                escape=true;
                continue;
            }
            if (escape) continue;
            if (page==Page::Match && !options && !resultPlayed && key==SDL_SCANCODE_TAB) {
                selectOwnScorePage(session.arena());
                continue;
            }
            if (scoresVisible() && (key==SDL_SCANCODE_PAGEUP || key==SDL_SCANCODE_PAGEDOWN)) {
                scorePage+=key==SDL_SCANCODE_PAGEUP ? -1 : 1;
                continue;
            }
            if (!options && page==Page::Practice) {
                if (key==prefs.keys[4]) bombPressed=true;
                else if (key==prefs.keys[5]) remotePressed=true;
                else if (key==SDL_SCANCODE_R) startPractice();
                if (key!=SDL_SCANCODE_TAB && key!=SDL_SCANCODE_RETURN && key!=SDL_SCANCODE_KP_ENTER) continue;
            }
            bool menu = options || page!=Page::Match || resultPlayed;
            if (menu) {
                if (key==SDL_SCANCODE_TAB || key==SDL_SCANCODE_DOWN || key==SDL_SCANCODE_RIGHT ||
                    key==SDL_SCANCODE_UP || key==SDL_SCANCODE_LEFT) {
                    navigate(key,(event.key.keysym.mod & KMOD_SHIFT)!=0);
                    continue;
                }
                if (!options && (page==Page::Browse || page==Page::Lobby) && (key==SDL_SCANCODE_PAGEDOWN || key==SDL_SCANCODE_PAGEUP)) {
                    int delta=key==SDL_SCANCODE_PAGEDOWN ? 1 : -1;
                    if (page==Page::Lobby) offset=std::max(0,offset+delta);
                    else offset=std::clamp(offset+5*delta,0,std::max(0,int(session.games().size())-5));
                    audio.play(Navigate);
                    continue;
                }
                if (key==SDL_SCANCODE_RETURN || key==SDL_SCANCODE_KP_ENTER ||
                    (key==SDL_SCANCODE_SPACE && (options || !keyboardFocus))) {
                    if (focus && !focus->field) activate=true;
                    else if (!options) { enter=true; audio.play(Confirm); }
                    continue;
                }
            }
            if (options || page!=Page::Match) continue;
            if (key==SDL_SCANCODE_SPACE && (!session.localFighter() || !session.localFighter()->alive)) {
                nextSpectator=true;
                audio.play(Navigate);
            }
            if (key==prefs.keys[4]) bombPressed=true;
            if (key==prefs.keys[5]) remotePressed=true;
        }
    }

    void frame(double dt) {
        time+=dt; frameDelta=dt;
        fpsWindow+=dt;
        ++frames;
        if (fpsWindow>=.5) {
            fps=static_cast<int>(std::lround(frames/fpsWindow));
            fpsWindow=0;
            frames=0;
        }
        updateCanvas();
        events();
        if (options && SDL_IsTextInputActive()) SDL_StopTextInput();
        startup+=std::min(dt,.05);
        float intro=prefs.calm?1.f:ease(startup,.48);
        float outro=quitSince<0?1.f:prefs.calm?0.f:1.f-ease(time-quitSince,.19);
        if (outro==0) { running=false; return; }
        if (nativeFade && (!introDone || quitSince>=0)) {
            if (SDL_SetWindowOpacity(window,intro*outro)!=0) nativeFade=false;
        }
        float gain=prefs.calm || page==Page::Match ? 1.f : ease(startup-.48,.6);
        audio.levels(int(prefs.music*gain*outro),int(prefs.effects*outro));
        if (!introDone && intro==1) { introDone=true; audio.start(); }
        session.update(dt,direction(),!options && bombPressed,!options && remotePressed);
        ScreenState current=session.state();
#ifndef __EMSCRIPTEN__
        if (webPort && (local || !session.hosting())) {
            web.stop();
            webPort=0;
        }
#endif
        if (current!=previous) {
            if (current==ScreenState::Lobby) route(Page::Lobby);
            if (current==ScreenState::Playing || current==ScreenState::Result) {
                if (current==ScreenState::Playing && options) closeOptions();
                route(Page::Match);
            }
            if (current==ScreenState::Lobby || current==ScreenState::Offline) {
                seenRound=0;
                audio.setMusic(Audio::MusicMode::Menu);
            }
            if (current==ScreenState::Offline && previous!=ScreenState::Offline &&
                !session.error().empty()) {
                if (options) closeOptions();
#ifdef __EMSCRIPTEN__
                route(Page::Welcome);
#else
                route(Page::Browse); session.scan(true);
#endif
            }
            previous=current;
        }
        updateCanvas();
        if (current==ScreenState::Playing || current==ScreenState::Result) {
            const Arena& a=session.arena();
            trackRound(a,seenRound!=a.round);
            if (seenRound!=a.round || a.tiles.empty()) {
                seenRound=a.round; lastPlaced=a.planted; lastBlast=a.exploded; spectator=0;
                lastPickup=0; pickupUntil=0; gasPlaced=false;
            } else {
                if (!gasPlaced && std::ranges::any_of(a.bombs,&Bomb::gas)) {
                    gasPlaced=true;
                    audio.play(Fanfare);
                } else if (a.planted!=lastPlaced && time-lastPlacementSound>.09) { audio.play(Place); lastPlacementSound=time; }
                if (a.exploded!=lastBlast) {
                    if (time-lastExplosionSound>=.075) {audio.play(Blast); lastExplosionSound=time;}
                }
                lastPlaced=a.planted; lastBlast=a.exploded;
                if (const auto* own=a.find(session.localId()); own && own->pickup>=ExtraBomb && own->pickup<=Gas && own->pickupSerial!=lastPickup) {
                    lastPickup=own->pickupSerial;
                    pickupIcon=own->pickup;
                    pickupMessage=itemNames[pickupIcon-ExtraBomb];
                    if (!own->upgraded) pickupMessage+=" · Maximum erreicht";
                    else if (pickupIcon==Remote) pickupMessage+=" freigeschaltet · "+keyName(5);
                    else if (pickupIcon==Kick) pickupMessage+=" · Gegen eine Bombe laufen";
                    else if (pickupIcon==Vault) pickupMessage+=" · Über Kisten und Mauern werfen";
                    else if (pickupIcon==Gas) pickupMessage+=" · Nächste Bombe · 5 s · Radius 3";
                    else pickupMessage+=" +1";
                    pickupUntil=time+2.0;
                    audio.play(Pickup);
                }
            }
        }
        bool captured=options, pendingClick=click;
        if (captured) click=false;
        controls.clear(); defaultFocus.reset(); group=0;
        settingsLayer=hoverSeen=false;
        background();
        switch (page) {
        case Page::Welcome: welcome(); break;
        case Page::Browse: browse(); break;
        case Page::Setup: setup(); break;
        case Page::Lobby: lobby(); break;
        case Page::Match: match(); break;
        case Page::Practice: training(); break;
        }
        if (!prefs.calm && page!=Page::Match && time-pageSince<.15)
            rect(-inset,0,canvasWidth,H,alpha(base,int(90*(1-ease(time-pageSince,.15)))));
        if (options) {
            group=0;
            click=captured && pendingClick;
            settingsLayer=true;
            settings();
        }
        if (!hoverSeen) hoverTarget.reset();
        finishFocus();
        if (!options && time<noticeUntil) {
            if (page==Page::Match) text(16,H-28,notice,16,alpha(mint,225),true,canvasWidth-240);
            else text(810,680,notice,16,alpha(mint,225),true,350);
        }
        if (art && !prefs.calm && page==Page::Welcome && !options && startup<.70 && pageSince==0)
            keyArt(Uint8(255*(1-ease(startup-.34,.36))));
        if (!nativeFade && (intro<1 || outro<1))
            rect(-inset,0,canvasWidth,H,{0,0,0,Uint8(255*(1-intro*outro))});
        SDL_RenderPresent(renderer);
    }
};
}

int run(int argc, char** argv) {
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY,"1");
    if (SDL_Init(SDL_INIT_VIDEO|SDL_INIT_TIMER)!=0) return 1;
    auto* window=SDL_CreateWindow("QBOMBER",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,W,H,
                                  SDL_WINDOW_HIDDEN|SDL_WINDOW_RESIZABLE|SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window) {SDL_Quit();return 1;}
    SDL_SetWindowMinimumSize(window,720,456);
    auto* renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE);
    if (!renderer) {SDL_DestroyWindow(window);SDL_Quit();return 1;}
    SDL_RenderSetLogicalSize(renderer,W,H);
    SDL_SetRenderDrawBlendMode(renderer,SDL_BLENDMODE_BLEND);
    int status=0;
    {
#ifdef __EMSCRIPTEN__
        static App app(window,renderer);
#else
        App app(window,renderer);
#endif
        auto assets=appPath()/"assets";
        app.loadArt(assets/"arena.bmp");
        std::ifstream mask(assets/"title.mask",std::ios::binary);
        app.title.loadMask(renderer,mask,App::titleWidth,App::titleHeight);
        auto iconPath=(assets/"icon.bmp").u8string();
        if (auto* icon=SDL_LoadBMP(reinterpret_cast<const char*>(iconPath.c_str()))) {
            SDL_SetWindowIcon(window,icon);
            SDL_FreeSurface(icon);
        }
        if (!app.materials.load(renderer) || !app.regular.load(renderer,assets/"regular.font") || !app.heavy.load(renderer,assets/"heavy.font")) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"QBOMBER","Spielressourcen fehlen. Der Ordner assets muss neben dem Programm liegen.",window);
            status=1;
        } else {
            app.audio.open(assets);
#ifdef __EMSCRIPTEN__
            app.prefs.fullscreen=false;
#else
            app.nativeFade=!app.prefs.calm && SDL_SetWindowOpacity(window,0.f)==0;
            app.setFullscreen(app.prefs.fullscreen);
#endif
            app.updateCanvas();
            app.backdrop();
            SDL_RenderPresent(renderer);
            SDL_ShowWindow(window);
            SDL_StartTextInput();
            if (argc>=2 && std::string_view(argv[1])=="--local") {
                app.local=true;
                if (app.prefs.name.empty()) app.prefs.name="Pilot";
                app.session.local(app.prefs.name,static_cast<uint8_t>(app.prefs.avatar));
                app.route(Page::Lobby);
            }
#ifdef __EMSCRIPTEN__
            emscripten_set_main_loop([] {
                static double last=emscripten_get_now();
                double now=emscripten_get_now();
                app.frame(std::min(.2,(now-last)/1000));
                last=now;
                if (!app.running) {
                    emscripten_cancel_main_loop();
                    app.session.leave();
                    EM_ASM({ location.replace('/'); });
                }
            },0,1);
#else
            SDL_RendererInfo info{};
            SDL_GetRendererInfo(renderer,&info);
            auto last=SDL_GetPerformanceCounter();
            while (app.running) {
                auto now=SDL_GetPerformanceCounter();
                double dt=static_cast<double>(now-last)/SDL_GetPerformanceFrequency();
                last=now;
                app.frame(dt);
                if (SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED) SDL_Delay(15);
                else if (!(info.flags&SDL_RENDERER_PRESENTVSYNC)) {
                    double spent=double(SDL_GetPerformanceCounter()-now)/SDL_GetPerformanceFrequency();
                    double budget=app.page==Page::Match ? 1./144 : 1./60;
                    if (spent<budget) SDL_Delay(Uint32((budget-spent)*1000));
                }
            }
            app.prefs.save();
#endif
        }
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}
}
